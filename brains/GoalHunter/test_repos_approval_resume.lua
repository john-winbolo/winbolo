-- =========================================================================
-- test_repos_approval_resume.lua -- standalone unit tests (2026-12-12) for
-- C.REPOS_APPROVAL_RESUME (bug fix, Andrew; debug session
-- 20261212_113145_1_g13_oil_helmloss_part9of21 bot1, brain ticks
-- 40054-40855): a passed swap vote lost its goal to take_cover / defend /
-- attack_base, the interrupt started PILL_REPOSITION_COOLDOWN_TICKS and the
-- approved row got REJECT{cooldown} until the approval ran out.
--   1. knob and presets
--   2. reposition_vote.cooldown_edge: interrupt during a held approval
--   3. goals.lua reposition pool: the approved row skips the cooldown
--   4. lgm_busy still waits for the builder, then the row comes back
--   5. knob off = old behaviour
-- No engine: path costs and roles are stubs.
--
-- Run from this directory:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_repos_approval_resume.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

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
_G.BRAIN_DEBUG_MODE = true
getmetatable(require("print2")).__call = function() end
for i = #ST.shots, 1, -1 do ST.shots[i] = nil end

local NOW = 40300
local function pill(mx, my)
  return { mx = mx, my = my, owner = "friendly", health = 15, in_tank = false }
end
-- Pill 11 = the approved swap pill (135,114). Pills 3 / 9 = other back pills.
local function world()
  return { tick = NOW, pills = { [11] = pill(135, 114), [3] = pill(111, 100), [9] = pill(150, 150) },
           bases = {} }
end
local function info(man)
  return { player_number = 1, man_status = man or C.LGM_INTANK, inboat = false,
           shells = 40, carried_pills = 0, players = {}, trees = 8,
           tankx = 130 * 256 + 128, tanky = 115 * 256 + 128, armour = 40,
           allies = 0, player_bots = 0 }
end
local ATTACK_GOAL = { kind = "attack_base", mx = 130, my = 115, target_id = 4 }

-- o: cooldown (ticks ago), deferred, approved (pid or false), man
local eval_repo = G._POOL_EVALUATORS[10]
local function repo(o)
  local st = { tick = NOW, perc = { enemy_tanks = {} }, phase = "mid",
               goal = o.goal or ATTACK_GOAL,
               _repo_approved_pid = (o.approved == nil) and 11 or (o.approved or nil),
               _repo_cd_deferred = o.deferred,
               _reposition_cooldown_tick = o.cooldown and (NOW - o.cooldown) or nil }
  local inf = info(o.man)
  return eval_repo(st, world(), inf, 130, 115, false, inf.shells, false), st
end

-- ── 1. knob ──────────────────────────────────────────────────────────────
print("1. knob and presets")
check("REPOS_APPROVAL_RESUME default true", C.REPOS_APPROVAL_RESUME == true, C.REPOS_APPROVAL_RESUME)
check("PRESETS.mast = false", C.PRESETS.mast.REPOS_APPROVAL_RESUME == false,
      C.PRESETS.mast.REPOS_APPROVAL_RESUME)
check("PRESETS.keel = false", C.PRESETS.keel.REPOS_APPROVAL_RESUME == false,
      C.PRESETS.keel.REPOS_APPROVAL_RESUME)

-- ── 2. cooldown_edge ─────────────────────────────────────────────────────
print("2. reposition_vote.cooldown_edge")
do
  local st = { _repo_approved_pid = 11 }
  RV.cooldown_edge(st, true, 40053)
  RV.cooldown_edge(st, false, 40098)   -- take_cover won: interrupt
  check("interrupt with approval held: no cooldown stamp", st._reposition_cooldown_tick == nil,
        st._reposition_cooldown_tick)
  check("  deferred flag set", st._repo_cd_deferred == true, st._repo_cd_deferred)
  RV.cooldown_edge(st, false, 40200)
  check("  still no stamp while the approval is held", st._reposition_cooldown_tick == nil,
        st._reposition_cooldown_tick)
  RV.cooldown_edge(st, true, 40300)    -- resumed
  check("resume clears the deferred flag", st._repo_cd_deferred == nil, st._repo_cd_deferred)
  st._repo_approved_pid = nil          -- consumed at pickup; carry and place
  RV.cooldown_edge(st, false, 40700)   -- placed: the move ended
  check("move ends after the approval is consumed: stamp", st._reposition_cooldown_tick == 40700,
        st._reposition_cooldown_tick)

  st = { _repo_approved_pid = 11 }
  RV.cooldown_edge(st, true, 40053)
  RV.cooldown_edge(st, false, 40098)
  st._repo_approved_pid = nil          -- approval expired, never resumed
  RV.cooldown_edge(st, false, 41600)
  check("approval gone unresumed: stamp then", st._reposition_cooldown_tick == 41600,
        st._reposition_cooldown_tick)
  check("  deferred flag cleared", st._repo_cd_deferred == nil, st._repo_cd_deferred)

  st = {}
  RV.cooldown_edge(st, true, 100)
  RV.cooldown_edge(st, false, 200)
  check("no approval: stamp at once (old rule)", st._reposition_cooldown_tick == 200,
        st._reposition_cooldown_tick)
end

-- ── 3. reposition pool ───────────────────────────────────────────────────
print("3. reposition pool: the approved row skips the cooldown")
do
  local r = repo({ cooldown = 200, deferred = true })
  check("approval held, cooldown running: no cooldown reject", r and r._reject ~= "cooldown",
        r and r._reject)
  check("  row is not rejected", r and r._reject == nil, r and r._reject)
  check("  target is the approved pill 11", r and r.goal.target_id == 11, r and r.goal.target_id)
  r = repo({ cooldown = 200, approved = false })
  check("no approval, cooldown running: cooldown reject", r and r._reject == "cooldown",
        r and r._reject)
end

-- ── 4. lgm_busy waits for the builder ────────────────────────────────────
print("4. lgm_busy waits for the builder")
do
  local r = repo({ cooldown = 200, deferred = true, man = C.LGM_INTANK + 1 })
  check("builder out: lgm_busy", r and r._reject == "lgm_busy", r and r._reject)
  r = repo({ cooldown = 200, deferred = true })
  check("builder back: row back, no reject", r and r._reject == nil, r and r._reject)
end

-- ── 5. knob off ──────────────────────────────────────────────────────────
print("5. knob off = old behaviour")
do
  C.REPOS_APPROVAL_RESUME = false
  local st = { _repo_approved_pid = 11 }
  RV.cooldown_edge(st, true, 40053)
  RV.cooldown_edge(st, false, 40098)
  check("interrupt with approval held: stamp at once", st._reposition_cooldown_tick == 40098,
        st._reposition_cooldown_tick)
  local r = repo({ cooldown = 200, deferred = true })
  check("approved row, cooldown running: cooldown reject", r and r._reject == "cooldown",
        r and r._reject)
  C.REPOS_APPROVAL_RESUME = true
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
