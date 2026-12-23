-- =========================================================================
-- test_repos_need_trees.lua -- standalone unit tests (2026-12-20) for
-- C.REPOS_NEED_TREES (bug fix, Andrew: "Both ideas seem good, can you refit
-- it"). A reposition picks the pill up and places it again; a place costs
-- PILL_PLACE_TREE_COST trees (x2 for a REPOSITION_DOUBLE pair). The old rule
-- never checked trees, so a tank with 2 trees shot its own pills down and
-- carried them off the board (arena refit_repos_trees_off: pill #8 off for
-- 77 s, never placed).
--   0. knob, presets, C_NAMES
--   1. reposition_vote.trees_need
--   2. RV.update: can_carry and the vote OPEN
--   3. RV.double_pick: a pair needs wood for both
--   4. a running pair with too few trees is released
--   5. goals.lua reposition pool: reject "no_trees" (BID and approved), the
--      dead-pill pickup and finishing_swap still run
--   6. knob off = old behaviour
-- No engine: path costs and roles are stubs.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_repos_need_trees.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local C      = require("constants")
C.REPAIR_BOOST, C.REPAIR_SMALL_TOPUP = false, false
local U      = require("util")
local cpf    = require("cpathfinder")
local threat = require("threat")
local PP     = require("pill_portfolio")
local danger = require("danger")
local squad  = require("squad")
local ally_state = require("ally_state")
local G      = require("goals")
local A      = require("attack")
local RV     = require("reposition_vote")
local ST     = require("shot_tracker")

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

-- ── Engine stand-ins ─────────────────────────────────────────────────────
cpf.influence_at   = function() return 0 end
cpf.smart_cost_dij_only = function() return 10 end
U.is_placeable     = function() return true end
U.los_coverage     = function() return 0 end
U.ttype            = function() return 4 end
U.ttype_peek       = function() return 4 end   -- REPOS_TREE_SCARCE forest count (no forest)
threat.at          = function() return 0 end
threat.coverage_at = function() return 0 end
threat.pill_at     = function() return 0 end
danger.should_panic_build = function() return false, 0, "test" end
danger.tank_fire_age = function() return nil, nil end
squad.blitz_shot_lines = function() return nil end
_G.cpf_dijkstra_lookup_by_kind = function() return 20 end
_G.cpf_estimate_tank_travel_ticks = function() return 50 end
_G.KIND_NORMAL = 0
ally_state.init()
C.FOCUS_SPIKE_ENABLED = false
PP.role_of = function(p) return p._role or "back" end
A.gpb_base = function() return nil, "no_base" end
for i = #ST.shots, 1, -1 do ST.shots[i] = nil end

local LOG = {}
_G.BRAIN_DEBUG_MODE = true
_G.BRAIN_POOL_VIZ = true
getmetatable(require("print2")).__call = function(_, s) LOG[#LOG + 1] = tostring(s) end
local function logged(pat)
  for _, l in ipairs(LOG) do if l:find(pat) then return l end end
  return nil
end

local NOW = 50000
local COST = C.PILL_PLACE_TREE_COST or 4
local function pill(mx, my, hp)
  return { mx = mx, my = my, owner = "friendly", health = hp or 15, in_tank = false }
end
local function info(trees, shells, carried)
  return { player_number = 0, man_status = C.LGM_INTANK, inboat = false,
           shells = shells or 40, carried_pills = carried or 0, players = {}, trees = trees,
           tankx = 100 * 256 + 128, tanky = 103 * 256 + 128, armour = 40,
           allies = 0, player_bots = 0, objects = {} }
end

-- ── 0. knob ──────────────────────────────────────────────────────────────
print("0. knob, presets, C_NAMES")
check("REPOS_NEED_TREES default true", C.REPOS_NEED_TREES == true, C.REPOS_NEED_TREES)
check("PRESETS.keel = false", C.PRESETS.keel.REPOS_NEED_TREES == false, C.PRESETS.keel.REPOS_NEED_TREES)
check("PRESETS.mast = false", C.PRESETS.mast.REPOS_NEED_TREES == false, C.PRESETS.mast.REPOS_NEED_TREES)
check("PILL_PLACE_TREE_COST = 4", COST == 4, COST)
do
  local seen = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do seen[n] = true end
  check("C_NAMES has REPOS_NEED_TREES", seen.REPOS_NEED_TREES)
end

-- ── 1. trees_need ────────────────────────────────────────────────────────
print("1. reposition_vote.trees_need")
do
  local s, h, n = RV.trees_need({}, info(2))
  check("2 trees: short, need 4", s == true and h == 2 and n == 4, tostring(s) .. " " .. n)
  check("3 trees: short", (RV.trees_need({}, info(3))) == true)
  check("4 trees: enough", (RV.trees_need({}, info(4))) == false)
  check("nil trees = 0: short", (RV.trees_need({}, info(nil))) == true)
  s, h, n = RV.trees_need({}, info(4), true)
  check("pair, 4 trees: short, need 8", s == true and n == 8, n)
  check("pair, 8 trees: enough", (RV.trees_need({}, info(8), true)) == false)
  s, h, n = RV.trees_need({ _repo_dbl = { phase = "p1" } }, info(6))
  check("running pair, 6 trees: short, need 8", s == true and n == 8, n)
end

-- ── 2. RV.update: can_carry and OPEN ─────────────────────────────────────
-- Pill 1 (100,100) is our won BID; pill 2 (106,108) is 10.0 away (a pair).
local function vworld()
  return { tick = NOW, pills = { [1] = pill(100, 100), [2] = pill(106, 108), [9] = pill(150, 150) },
           bases = {} }
end
local function vstate()
  local cands = {}
  for _, pid in ipairs({ 1, 2, 9 }) do cands[#cands + 1] = { pid = pid, eligible = true, score = pid } end
  return {
    tick = NOW, phase = "mid",
    goal = { kind = "capture_pill", reposition = true, target_id = 1, mx = 100, my = 100 },
    _repo_candidate = { pid = 1, mx = 100, my = 100, score = 20 },
    _repo_score = { tick = NOW, cands = cands, counts = { back = 6, front = 3 }, targets = { back = 3, front = 3 } },
  }
end
local function outbox(st, pat)
  for _, m in ipairs(st._repo_outbox or {}) do if m:find(pat) then return m end end
  return nil
end
local function step(st, w, inf, t)
  st.tick, w.tick = t, t
  RV.update(st, w, inf, t)
  return st
end
print("2. RV.update: can_carry and the vote OPEN")
do
  local st = step(vstate(), vworld(), info(2), NOW)
  check("2 trees: can_carry false", st._repo_candidate.can_carry == false, st._repo_candidate.can_carry)
  check("2 trees: no vote opened", outbox(st, "^/info rvo") == nil and st._repo_my_vote == nil,
        st._repo_outbox and st._repo_outbox[1])
  LOG = {}
  st = step(vstate(), vworld(), info(4), NOW)
  check("4 trees: can_carry true", st._repo_candidate.can_carry == true, st._repo_candidate.can_carry)
  check("4 trees: a single vote (no pill 2)", outbox(st, "^/info rvo 1 100 100 20$"),
        st._repo_outbox and st._repo_outbox[1])
  if HAS_PRINT2 then
    check("REPO_DOUBLE single why=trees", logged("REPO_DOUBLE t=%d+ pill#1 single why=trees"), LOG[1])
  end
  st = step(vstate(), vworld(), info(8), NOW)
  check("8 trees: the pair vote", outbox(st, "^/info rvo 1 100 100 20 2 106 108$"),
        st._repo_outbox and st._repo_outbox[1])
end

-- ── 3. double_pick ───────────────────────────────────────────────────────
print("3. RV.double_pick")
do
  local c = { pid = 1, mx = 100, my = 100, score = 20 }
  local pk, why, r = RV.double_pick(vstate(), vworld(), info(7), NOW, c)
  check("7 trees: no pair, why=trees", pk == nil and why == "trees", why)
  check("  r.trees = 7", r.trees == 7, r.trees)
  pk, why = RV.double_pick(vstate(), vworld(), info(8), NOW, c)
  check("8 trees: pill 2 picked", pk ~= nil and pk.pid2 == 2, why)
end

-- ── 4. a running pair is released ────────────────────────────────────────
print("4. a running pair with too few trees is released")
do
  LOG = {}
  local st, w = vstate(), vworld()
  step(st, w, info(8), NOW)
  step(st, w, info(8), NOW + 1)
  check("pass: pair in phase p1", st._repo_dbl and st._repo_dbl.phase == "p1", st._repo_dbl and st._repo_dbl.phase)
  w.pills[1].health = 0
  step(st, w, info(8, 25), NOW + 50)
  check("pill 1 consumed: phase pickup", st._repo_dbl and st._repo_dbl.phase == "pickup",
        st._repo_dbl and st._repo_dbl.phase)
  -- the builder spent 4 trees on a road: 4 left, pill 1 can still be placed
  w.pills[1].in_tank = true
  step(st, w, info(4, 25, 1), NOW + 80)
  check("4 trees: pair released", st._repo_dbl == nil, st._repo_dbl and st._repo_dbl.phase)
  check("  no approval on pill 2", st._repo_approved_pid ~= 2, st._repo_approved_pid)
  if HAS_PRINT2 then
    check("  REPO_DOUBLE release why=no_trees", logged("REPO_DOUBLE t=%d+ pill#1%+#2 release why=no_trees"), "")
  end
end

-- ── 5. reposition pool ───────────────────────────────────────────────────
-- Pill 11 (135,114) is the pick; pills 3 / 9 are other back pills.
local function pworld(o)
  o = o or {}
  local p11 = pill(135, 114, o.hp11)
  return { tick = NOW, pills = { [11] = p11, [3] = pill(111, 100), [9] = pill(150, 150) }, bases = {} }
end
local eval_repo = G._POOL_EVALUATORS[10]
local ATTACK_GOAL = { kind = "attack_base", mx = 130, my = 115, target_id = 4 }
-- o: trees, approved (pid or nil), goal, hp11, shells
local function repo(o)
  local st = { tick = NOW, perc = { enemy_tanks = {} }, phase = "mid", goal = o.goal or ATTACK_GOAL,
               _repo_approved_pid = o.approved }
  local inf = info(o.trees, o.shells)
  inf.tankx, inf.tanky = 130 * 256 + 128, 115 * 256 + 128
  return eval_repo(st, pworld(o), inf, 130, 115, false, inf.shells, false), st
end
print("5. reposition pool")
do
  LOG = {}
  local r = repo({ trees = 2 })
  check("BID, 2 trees: reject no_trees", r and r._reject == "no_trees", r and r._reject)
  check("  desc names the trees", r and (r.desc or ""):find("REJECT{no_trees} trees 2<4", 1, true) ~= nil,
        r and r.desc)
  if HAS_PRINT2 then
    check("  REPOS_NEED_TREES logged", logged("REPOS_NEED_TREES t=%d+ reject pill#%d+@%(%d+,%d+%) trees=2 need=4"),
          LOG[#LOG])
  end
  r = repo({ trees = 4 })
  check("BID, 4 trees: no reject", r and r._reject == nil, r and r._reject)
  r = repo({ trees = 3, approved = 11 })
  check("approved, 3 trees: reject no_trees", r and r._reject == "no_trees", r and r._reject)
  if HAS_PRINT2 then
    check("  logged as approved", logged("trees=3 need=4 approved"), LOG[#LOG])
  end
  -- The approved pill is already dead on the ground (REPOS_DEAD_PILL_PICKUP):
  -- pick it up even without trees (it is off the board either way).
  r = repo({ trees = 0, approved = 11, hp11 = 0 })
  check("approved pill dead: no no_trees reject", r and r._reject ~= "no_trees", r and r._reject)
  -- We shot our committed pill dead: finishing_swap runs the pickup.
  r = repo({ trees = 0, hp11 = 0,
             goal = { kind = "capture_pill", reposition = true, target_id = 11, mx = 135, my = 114 } })
  check("finishing_swap still wins over no_trees", r and r._reject == "finishing_swap", r and r._reject)
end

-- ── 6. knob off ──────────────────────────────────────────────────────────
print("6. knob off = old behaviour")
do
  C.REPOS_NEED_TREES = false
  local r = repo({ trees = 0 })
  check("BID, 0 trees: no reject", r and r._reject == nil, r and r._reject)
  local st = step(vstate(), vworld(), info(0), NOW)
  check("0 trees: can_carry true", st._repo_candidate.can_carry == true, st._repo_candidate.can_carry)
  check("0 trees: the pair vote", outbox(st, "^/info rvo 1 100 100 20 2 106 108$"),
        st._repo_outbox and st._repo_outbox[1])
  C.REPOS_NEED_TREES = true
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
