-- =========================================================================
-- test_pool6_after_backfill.lua -- standalone unit test (2026-12-12) for
-- C.POOL6_PICK_AFTER_BACKFILL. On a replan build_eval_queue empties
-- pool_partial; finalize_pools fills pool 6 again from cost_cache (the
-- backfill). The pool-6 factor pick (POOL6_PICK_WITH_FACTORS) must run
-- after that backfill, or the pool keeps the lowest RAW cost.
-- Scene: the g13n arena, brain tick 1,133 (recorded game np7/np8):
--   #8  hostile (125,132), raw 159.5, factors 0.946 -> 150.9
--   #12 neutral (129,122), raw 195.8, factors 0.804 x 0.75 -> 118.1
-- cpf.influence_at is stubbed (0 everywhere: x1). No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_pool6_after_backfill.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C   = require("constants")
-- The #12 case leans on the old x0.75 for every neutral pill; the
-- NEUTRAL_NEAR_ENEMY_ONLY rule (2026-12-18) is tested in test_pool6_neutral.
C.NEUTRAL_NEAR_ENEMY_ONLY = false
_G.TERRAIN_MASK = 0x0F
_G.TERRAIN_MINE_FLAG = 0x40
_G.get_terrain = function() return C.T_GRASS end

local cpf = require("cpathfinder")
local G   = require("goals")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print("  FAIL " .. name .. (got ~= nil and ("  got=" .. tostring(got)) or "")) end
end

cpf.influence_at = function() return 0 end

print("defaults and presets")
check("POOL6_PICK_AFTER_BACKFILL default true", C.POOL6_PICK_AFTER_BACKFILL == true)
for _, pn in ipairs({ "keel", "mast" }) do
  check(pn .. ": POOL6_PICK_AFTER_BACKFILL false", C.PRESETS[pn].POOL6_PICK_AFTER_BACKFILL == false)
end

-- Tank at (137,109) as in the game.
local P8  = { owner = "hostile", health = 15, mx = 125, my = 132, last_seen = 1133 }
local P12 = { owner = "neutral", health = 13, mx = 129, my = 122, last_seen = 1133 }
local function scene()
  local state = {
    phase = "middle", tick = 1133, _inf_ub = false,
    cost_cache = {
      ["6:8"]  = { cost = 159.5, tick = 1114 },
      ["6:12"] = { cost = 195.8, tick = 1108 },
    },
    pool_partial = {},   -- emptied by build_eval_queue on the replan
    eval_queue = {
      { pool = 6, id = 8,  obj = P8 },
      { pool = 6, id = 12, obj = P12 },
    },
    eval_queue_pos = 1,
  }
  local info = { tankx = 137 * 256 + 128, tanky = 109 * 256 + 128 }
  return state, info
end

-- The backfill + pick part of finalize_pools, the same calls in the same
-- order (finalize_pools needs a full world; G.pool6_backfill_pick is the
-- seam it uses).
print("pick after the backfill")
local saved = C.POOL6_PICK_AFTER_BACKFILL
local st, info = scene()
G.pool6_backfill_pick(st, info)
local pr = st.pool_partial[6]
check("on: picks neutral #12", pr and pr.best_id == 12, pr and pr.best_id)
check("on: keeps #12 RAW cost (factors come once, later)", pr and math.abs(pr.best_cost - 195.8) < 1e-9, pr and pr.best_cost)
check("on: best_obj is the #12 record", pr and pr.best_obj == P12)

C.POOL6_PICK_AFTER_BACKFILL = false
st, info = scene()
G.pool6_backfill_pick(st, info)
pr = st.pool_partial[6]
check("off: raw pick #8 (old order)", pr and pr.best_id == 8, pr and pr.best_id)
check("off: no pill record on backfill rows", pr and pr.candidates[1].obj == nil)
C.POOL6_PICK_AFTER_BACKFILL = saved

st, info = scene()
st.cost_cache["6:12"]._reject = "ally_claimed"
G.pool6_backfill_pick(st, info)
check("on: rejected #12 is skipped -> #8", st.pool_partial[6].best_id == 8, st.pool_partial[6].best_id)

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
