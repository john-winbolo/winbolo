-- =========================================================================
-- test_repos_dead_pill_pickup.lua -- standalone unit tests (2026-12-05) for
-- C.REPOS_DEAD_PILL_PICKUP (bug fix, Andrew; debug session
-- 20261205_213607_3_shakedown_bcb bot1 t=52618): a REPOSITION_DOUBLE pill 2
-- shot down to its last shell. The capture goal went goal_invalid at 0
-- shells with the kill shell still in flight, the reposition pool rejected
-- the pill for low_ammo, refuel won and the dead pill stayed on the ground.
--   1. knob and presets
--   2. reposition_vote.dead_pickup
--   3. goals.lua reposition pool: dead / kill-shell pill needs no shells
--   4. a live pill with 0 shells is still rejected
--   5. knob off = old behaviour
-- No engine: path costs and roles are stubs.
--
-- Run from this directory:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_repos_dead_pill_pickup.lua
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

-- Capture every print2 line.
local LOG = {}
_G.BRAIN_DEBUG_MODE = true
local p2mt = getmetatable(require("print2"))
p2mt.__call = function(_, s) LOG[#LOG + 1] = tostring(s) end
local function count(pat)
  local n = 0
  for _, l in ipairs(LOG) do if l:find(pat) then n = n + 1 end end
  return n
end

local function in_flight(n)
  for i = #ST.shots, 1, -1 do ST.shots[i] = nil end
  for i = 1, n do ST.shots[i] = { status = "in_flight", fire_tick = 0 } end
end

local NOW = 52618
local function pill(mx, my, hp)
  return { mx = mx, my = my, owner = "friendly", health = hp or 15, in_tank = false }
end
-- Pill 1 = REPOSITION_DOUBLE pill 1 (in our tank). Pill 2 = the reposition
-- target (130,121). Pill 3 / 9 = other back pills.
local function world(hp2)
  local ps = { [1] = pill(128, 124, 0), [2] = pill(130, 121, hp2), [3] = pill(111, 100),
               [9] = pill(150, 150) }
  ps[1].in_tank = true
  return { tick = NOW, pills = ps, bases = {} }
end
local function info(shells, carried)
  return { player_number = 1, man_status = C.LGM_INTANK, inboat = false,
           shells = shells, carried_pills = carried or 1, players = {},
           tankx = 125 * 256 + 128, tanky = 118 * 256 + 128, armour = 40,
           allies = 0, player_bots = 0 }
end
local REFUEL_GOAL = { kind = "refuel_at_base", mx = 133, my = 111, target_id = 6 }
local function repos_goal(pid)
  return { kind = "capture_pill", reposition = true, target_id = pid, mx = 130, my = 121 }
end

-- o: hp2, shells, goal, dbl (default true), cooldown, inflight
local eval_repo = G._POOL_EVALUATORS[10]
local function repo(o)
  in_flight(o.inflight or 0)
  local w = world(o.hp2)
  local dbl = o.dbl ~= false
  local st = { tick = NOW, perc = { enemy_tanks = {} }, phase = "mid",
               goal = o.goal or { kind = "none", mx = 0, my = 0 },
               _repo_approved_pid = 2,
               _repo_dbl = dbl and { p1 = 1, p2 = 2, phase = "p2", carried0 = 0 } or nil,
               _reposition_cooldown_tick = o.cooldown and (NOW - 10) or nil }
  local inf = info(o.shells or 0, dbl and 1 or 0)
  return eval_repo(st, w, inf, 125, 118, false, inf.shells, false), st
end

-- ── 1. knob ──────────────────────────────────────────────────────────────
print("1. knob and presets")
check("REPOS_DEAD_PILL_PICKUP default true", C.REPOS_DEAD_PILL_PICKUP == true, C.REPOS_DEAD_PILL_PICKUP)
check("PRESETS.mast = false", C.PRESETS.mast.REPOS_DEAD_PILL_PICKUP == false,
      C.PRESETS.mast.REPOS_DEAD_PILL_PICKUP)
check("PRESETS.keel = false", C.PRESETS.keel.REPOS_DEAD_PILL_PICKUP == false,
      C.PRESETS.keel.REPOS_DEAD_PILL_PICKUP)
local PR = require("pool_render")
local named = false
for _, n in ipairs(PR.C_NAMES) do if n == "REPOS_DEAD_PILL_PICKUP" then named = true end end
check("in pool_render C_NAMES", named, named)

-- ── 2. dead_pickup ───────────────────────────────────────────────────────
print("2. reposition_vote.dead_pickup")
do
  local st = { tick = NOW, _repo_approved_pid = 2 }
  in_flight(1)
  local pid, p, why = RV.dead_pickup(st, world(1), info(0))
  check("hp 1, 0 shells, 1 shell in flight: pill 2", pid == 2 and why == "kill_shell_in_flight", why)
  in_flight(1)
  pid = RV.dead_pickup(st, world(2), info(0))
  check("hp 2, 1 shell in flight: nil", pid == nil, pid)
  in_flight(0)
  pid = RV.dead_pickup(st, world(1), info(0))
  check("hp 1, no shell in flight: nil", pid == nil, pid)
  in_flight(1)
  pid = RV.dead_pickup(st, world(1), info(3))
  check("live pill with shells left: nil (normal gates)", pid == nil, pid)
  in_flight(0)
  pid, p, why = RV.dead_pickup(st, world(0), info(0))
  check("dead pill on the ground: pill 2", pid == 2 and why == "dead", why)
  local w = world(0); w.pills[2].in_tank = true
  pid = RV.dead_pickup(st, w, info(0))
  check("dead pill in a tank: nil", pid == nil, pid)
  pid = RV.dead_pickup({ tick = NOW }, world(0), info(0))
  check("no approval: nil", pid == nil, pid)
end

-- ── 3. reposition pool ───────────────────────────────────────────────────
print("3. reposition pool: committed pill needs no shells")
do
  LOG = {}
  -- The session: goal cleared (goal_invalid) at 0 shells, kill shell in flight.
  local r = repo({ hp2 = 1, shells = 0, inflight = 1 })
  check("kill shell in flight, goal none: no reject", r and r._reject == nil, r and r._reject)
  check("  target pill 2", r and r.goal.target_id == 2, r and r.goal.target_id)
  -- C.REPOSITION_HANDOFF_ON_DEFEND: the LOCK row also pays the travel to the pill.
  local lock_exp = (C.PILL_REPOSITION_LOCK_COST or 30)
    + (C.REPOSITION_HANDOFF_ON_DEFEND and G.repo_pill_travel({}, 2, world(1).pills[2], false) or 0)
  check("  lock cost", r and r.cost == lock_exp, r and r.cost)
  -- Goal held on pill 2 (init.lua keeps it): the pool row holds it too.
  r = repo({ hp2 = 1, shells = 0, inflight = 1, goal = repos_goal(2) })
  check("kill shell in flight, goal held: no low_ammo", r and r._reject == nil, r and r._reject)
  -- Refuel already won: the low_shells_refuel gate does not hold the pickup.
  r = repo({ hp2 = 1, shells = 0, inflight = 1, goal = REFUEL_GOAL })
  check("kill shell in flight, goal refuel: no low_shells_refuel", r and r._reject == nil, r and r._reject)
  -- Pill 2 dead on the ground, refuel goal (t=52628 in the session).
  r = repo({ hp2 = 0, shells = 0, goal = REFUEL_GOAL })
  check("dead pill 2, 0 shells, goal refuel: picked up", r and r._reject == nil and r.goal.target_id == 2,
        r and (r._reject or r.goal.target_id))
  -- A single move (no pair), dead approved pill, per-bot cooldown running.
  r = repo({ hp2 = 0, shells = 0, dbl = false, cooldown = true })
  check("single, dead pill, 0 shells, cooldown: picked up", r and r._reject == nil and r.goal.target_id == 2,
        r and (r._reject or r.goal.target_id))
  -- Goal held on the dead pill: finishing_swap (the held goal does the pickup).
  r = repo({ hp2 = 0, shells = 0, goal = repos_goal(2) })
  check("dead pill, goal held: finishing_swap", r and r._reject == "finishing_swap", r and r._reject)
  if HAS_PRINT2 then
    check("REPOS_DEAD_PICKUP logged", count("^REPOS_DEAD_PICKUP t=%d+ pill#2@%(130,121%) why=") >= 1, count("REPOS_DEAD_PICKUP"))
  end
  -- Once per pill and why on one state.
  LOG = {}
  in_flight(1)
  local st = { tick = NOW, _repo_approved_pid = 2 }
  RV.dead_pickup(st, world(1), info(0))
  RV.dead_pickup(st, world(1), info(0))
  RV.dead_pickup(st, world(0), info(0))
  RV.dead_pickup(st, world(0), info(0))
  if HAS_PRINT2 then
    check("log once per why (2 lines for 4 calls)", count("REPOS_DEAD_PICKUP") == 2, count("REPOS_DEAD_PICKUP"))
  end
end

-- ── 4. live pill, 0 shells ───────────────────────────────────────────────
print("4. live pill with 0 shells is still rejected")
do
  local r = repo({ hp2 = 1, shells = 0, inflight = 0 })
  check("hp 1, no shell in flight: low_ammo", r and r._reject == "low_ammo", r and r._reject)
  r = repo({ hp2 = 2, shells = 0, inflight = 1 })
  check("hp 2, 1 shell in flight: low_ammo", r and r._reject == "low_ammo", r and r._reject)
  r = repo({ hp2 = 15, shells = 0, inflight = 0, dbl = false, goal = repos_goal(2) })
  check("single, held goal, full pill, 0 shells: low_ammo", r and r._reject == "low_ammo", r and r._reject)
end

-- ── 5. knob off ──────────────────────────────────────────────────────────
print("5. knob off = old behaviour")
do
  C.REPOS_DEAD_PILL_PICKUP = false
  LOG = {}
  local r = repo({ hp2 = 1, shells = 0, inflight = 1 })
  check("kill shell in flight: low_ammo", r and r._reject == "low_ammo", r and r._reject)
  r = repo({ hp2 = 1, shells = 0, inflight = 1, goal = repos_goal(2) })
  check("goal held, kill shell in flight: low_ammo", r and r._reject == "low_ammo", r and r._reject)
  r = repo({ hp2 = 0, shells = 0, goal = REFUEL_GOAL })
  check("dead pill 2, goal refuel: not a pill 2 pickup", r and (r._reject ~= nil or r.goal.target_id ~= 2),
        r and (r._reject or r.goal.target_id))
  check("dead_pickup returns nil", RV.dead_pickup({ tick = NOW, _repo_approved_pid = 2 }, world(0), info(0)) == nil, "")
  check("no REPOS_DEAD_PICKUP line", count("REPOS_DEAD_PICKUP") == 0, count("REPOS_DEAD_PICKUP"))
  C.REPOS_DEAD_PILL_PICKUP = true
end

in_flight(0)
print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
