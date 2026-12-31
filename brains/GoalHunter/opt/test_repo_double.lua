-- =========================================================================
-- test_repo_double.lua -- standalone unit tests (2026-12-05) for
-- C.REPOSITION_DOUBLE (Andrew, 2026-12-05): one reposition vote moves two
-- close back pills (reposition_vote.lua, comms.lua, goals.lua, attack.lua).
--   1. knobs and presets
--   2. M.double_pick: range 10 / 11, surplus, front, carried, shells, base
--   3. vote messages: 7-field rvo, old 4-field rvo, rvn with pill 2
--   4. OPEN / resolve / execution: pill 1, pickup, pill 2 (and refuel)
--   5. voter ballots: a NO on pill 2 fails the pair; fallback single vote
--   6. knob off = old behaviour
--   7. GPB team cap and goals.lua (pill 2 forced, double_wait)
-- No engine: roles, path costs and the base pick are stubs.
--
-- Run from this directory:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_repo_double.lua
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
local comms  = require("comms")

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

-- The base pick: BASE = nil means "no usable base".
local BASE = { 5, { mx = 104, my = 112 }, 20 }
local BASE_NEED = nil
A.gpb_base = function(state, world, info, now, fx, fy, tx, ty, need)
  BASE_NEED = need
  if not BASE then return nil, "no_base" end
  return BASE[1], BASE[2], BASE[3]
end

-- Capture every print2 line.
local LOG = {}
_G.BRAIN_DEBUG_MODE = true
local p2mt = getmetatable(require("print2"))
p2mt.__call = function(_, s) LOG[#LOG + 1] = tostring(s) end
local function logged(pat)
  for _, l in ipairs(LOG) do if l:find(pat) then return l end end
  return nil
end

local NOW = 50000
local ME  = 0
local function pill(mx, my, hp)
  return { mx = mx, my = my, owner = "friendly", health = hp or 15, in_tank = false }
end
-- Pill 1 (100,100), pill 2 (106,108): distance 10.0. Pill 3 (111,100):
-- distance 11.0. Pill 9 far.
local function world(o)
  o = o or {}
  local ps = { [1] = pill(100, 100), [2] = pill(106, 108, o.hp2), [3] = pill(111, 100),
               [9] = pill(150, 150) }
  if o.no2 then ps[2] = nil end
  return { tick = NOW, pills = ps, bases = {} }
end
local function info(shells, carried)
  return { player_number = ME, man_status = C.LGM_INTANK, inboat = false,
           shells = shells or 40, carried_pills = carried or 0, players = {}, trees = 8,
           tankx = 100 * 256 + 128, tanky = 103 * 256 + 128, armour = 40 }
end
-- The cached scan (goals.eval_reposition_pill): candidates best score first.
local function scan(o)
  o = o or {}
  local cands = {}
  for _, pid in ipairs(o.order or { 1, 3, 2, 9 }) do
    cands[#cands + 1] = { pid = pid, eligible = true, score = pid }
  end
  return { tick = NOW, cands = cands,
           counts  = { back = o.back or 6, front = o.front or 3 },
           targets = { back = 3, front = 3 } }
end
local function state(o)
  o = o or {}
  return {
    tick = NOW, phase = "mid",
    goal = { kind = "capture_pill", reposition = true, target_id = 1, mx = 100, my = 100 },
    _repo_candidate = { pid = 1, mx = 100, my = 100, score = 20, can_carry = true },
    _repo_score = scan(o),
  }
end
local function cand() return { pid = 1, mx = 100, my = 100, score = 20 } end
local function outbox(st, pat)
  for _, m in ipairs(st._repo_outbox or {}) do if m:find(pat) then return m end end
  return nil
end

-- ── 1. knobs ─────────────────────────────────────────────────────────────
print("1. knobs and presets")
check("REPOSITION_DOUBLE default true", C.REPOSITION_DOUBLE == true, C.REPOSITION_DOUBLE)
check("REPOSITION_DOUBLE_RANGE = 10", C.REPOSITION_DOUBLE_RANGE == 10, C.REPOSITION_DOUBLE_RANGE)
check("PRESETS.mast REPOSITION_DOUBLE = false", C.PRESETS.mast.REPOSITION_DOUBLE == false,
      C.PRESETS.mast.REPOSITION_DOUBLE)
check("PRESETS.keel REPOSITION_DOUBLE = false", C.PRESETS.keel.REPOSITION_DOUBLE == false,
      C.PRESETS.keel.REPOSITION_DOUBLE)

-- ── 2. M.double_pick ─────────────────────────────────────────────────────
print("2. double_pick")
do
  local pk, why, r = RV.double_pick(state(), world(), info(40), NOW, cand())
  check("pair within 10: pill 2 (d=10.0) picked", pk and pk.pid2 == 2 and why == "ok", why)
  check("pill 3 at 11 rejected for range", r.rej[1] == "#3:range(11.0)", r.rej[1])
  check("plan straight with 40 shells", pk and pk.plan == "straight", pk and pk.plan)
  -- only pill 3 near: at 11 -> single
  local w = world({ no2 = true })
  pk, why, r = RV.double_pick(state({ order = { 1, 3, 9 } }), w, info(40), NOW, cand())
  check("11 tiles: single, why=range", pk == nil and why == "range", why)
  -- pill 2 just inside the range when the range is 10 exactly, out at 9
  C.REPOSITION_DOUBLE_RANGE = 9
  pk, why = RV.double_pick(state(), world(), info(40), NOW, cand())
  check("range 9: pill 2 at 10 out", pk == nil and why == "range", why)
  C.REPOSITION_DOUBLE_RANGE = 10

  pk, why = RV.double_pick(state({ back = 4 }), world(), info(40), NOW, cand())
  check("back surplus 1: single, why=low_surplus", pk == nil and why == "low_surplus", why)
  pk, why = RV.double_pick(state({ back = 5 }), world(), info(40), NOW, cand())
  check("back surplus 2: pair", pk ~= nil, why)
  pk, why = RV.double_pick(state({ front = 2 }), world(), info(40), NOW, cand())
  check("front missing 1: single, why=front", pk == nil and why == "front", why)
  pk, why = RV.double_pick(state({ front = 1 }), world(), info(40), NOW, cand())
  check("front missing 2: pair", pk ~= nil, why)
  pk, why = RV.double_pick(state({ front = 5 }), world(), info(40), NOW, cand())
  check("front over target: pair (single rule)", pk ~= nil, why)
  pk, why = RV.double_pick(state(), world(), info(40, 1), NOW, cand())
  check("carried 1: single, why=carry", pk == nil and why == "carry", why)
  pk, why = RV.double_pick(state(), world(), info(40, 2), NOW, cand())
  check("carried 2: single, why=carry", pk == nil and why == "carry", why)

  BASE = { 5, { mx = 104, my = 112 }, 20 }
  pk, why = RV.double_pick(state(), world(), info(20), NOW, cand())
  check("shells 20 < 30: plan refuel at base #5", pk and pk.plan == "refuel" and pk.base_id == 5,
        pk and pk.plan)
  check("base need = pill 2 health - (20 - 15) = 10", BASE_NEED == 10, BASE_NEED)
  BASE = { 5, { mx = 104, my = 112 }, 41 }
  pk, why, r = RV.double_pick(state(), world(), info(20), NOW, cand())
  check("trip 41 > 40: single, why=shells", pk == nil and why == "shells", why)
  BASE = nil
  pk, why, r = RV.double_pick(state(), world(), info(20), NOW, cand())
  check("no base: single, why=shells", pk == nil and why == "shells", why)
  check("reject reason names the base", table.concat(r.rej, ","):find("#2:shells/no_base", 1, true) ~= nil,
        table.concat(r.rej, ","))
  BASE = { 5, { mx = 104, my = 112 }, 20 }
end

-- ── 3. vote messages ─────────────────────────────────────────────────────
print("3. vote messages")
do
  local st = {}
  LOG = {}
  comms.process_message(1, "/info rvo 1 100 100 20 2 106 108", NOW, st)
  local op = st._repo_rx_open and st._repo_rx_open[1]
  check("7-field rvo: pill 1", op and op.pid == 1 and op.mx == 100 and op.score == 20, op and op.pid)
  check("7-field rvo: pill 2", op and op.pid2 == 2 and op.mx2 == 106 and op.my2 == 108, op and op.pid2)
  if HAS_PRINT2 then
    check("REPO_RX log shows pill2", logged("REPO_RX rvo from p1 pill=1 @%(100,100%) score=20 pill2=2"), "")
  end
  st = {}
  comms.process_message(1, "/info rvo 1 100 100 20", NOW, st)
  op = st._repo_rx_open and st._repo_rx_open[1]
  check("old 4-field rvo still parsed", op and op.pid == 1 and op.pid2 == nil, op and op.pid)
  st = {}
  comms.process_message(1, "/info rvo 1 100 100 20 2", NOW, st)
  check("5-field rvo ignored (no crash)", st._repo_rx_open == nil, st._repo_rx_open)
  st = {}
  comms.process_message(1, "/info rvn 1 2", NOW, st)
  local v = st._repo_rx_votes and st._repo_rx_votes[1]
  check("rvn with pill 2", v and v.pid == 1 and v.no and v.no2 == 2, v and v.no2)
  st = {}
  comms.process_message(1, "/info rvn 1", NOW, st)
  v = st._repo_rx_votes and st._repo_rx_votes[1]
  check("old rvn", v and v.pid == 1 and v.no and v.no2 == nil, v and v.no2)
end

-- Runs RV.update; returns the state.
local function step(st, w, inf, t)
  st.tick, w.tick = t, t
  RV.update(st, w, inf, t)
  return st
end

-- ── 4. OPEN / resolve / execution ────────────────────────────────────────
print("4. pair: open, pass, pill 1, pickup, pill 2")
do
  LOG = {}
  local st, w = state(), world()
  step(st, w, info(40), NOW)
  check("rvo carries pill 2", outbox(st, "^/info rvo 1 100 100 20 2 106 108$"), st._repo_outbox and st._repo_outbox[1])
  if HAS_PRINT2 then
    check("OPEN log pill#1+#2", logged("REPO_VOTE t=%d+ OPEN pill#1%+#2 @"), "")
    check("REPO_DOUBLE pick log", logged("REPO_DOUBLE t=%d+ pill#1%+#2 pick d=10.0 plan=straight"), "")
    check("REPO_DOUBLE log gives the range reject", logged("rej=#3:range%(11.0%)"), "")
  end
  check("vote holds pill 2", st._repo_my_vote and st._repo_my_vote.pid2 == 2, "")
  step(st, w, info(40), NOW + 1)
  check("pass: approval pill 1", st._repo_approved_pid == 1, st._repo_approved_pid)
  check("pair in phase p1", st._repo_dbl and st._repo_dbl.phase == "p1" and st._repo_dbl.p2 == 2, "")
  -- pill 1 shot down
  w.pills[1].health = 0
  step(st, w, info(25), NOW + 50)
  check("pill 1 consumed: rvx 1", outbox(st, "^/info rvx 1 "), "")
  check("phase pickup", st._repo_dbl and st._repo_dbl.phase == "pickup", st._repo_dbl and st._repo_dbl.phase)
  check("recent memory starts at pill 1", st._repo_last_seen_tick == NOW + 50, st._repo_last_seen_tick)
  check("no new vote while the pair runs", st._repo_my_vote == nil, "")
  -- pill 1 in the tank
  w.pills[1].in_tank = true
  step(st, w, info(25, 1), NOW + 80)
  check("picked up: phase p2", st._repo_dbl and st._repo_dbl.phase == "p2", st._repo_dbl and st._repo_dbl.phase)
  check("approval moves to pill 2", st._repo_approved_pid == 2 and st._repo_approved_tick == NOW + 80,
        st._repo_approved_pid)
  check("approval switch keeps pill 2 (goal still pill 1)", (step(st, w, info(25, 1), NOW + 81))._repo_approved_pid == 2,
        st._repo_approved_pid)
  -- pill 2 shot down
  st._repo_outbox = {}
  w.pills[2].health = 0
  step(st, w, info(10, 1), NOW + 150)
  check("pill 2 consumed: rvx 2", outbox(st, "^/info rvx 2 "), "")
  check("pair done", st._repo_dbl == nil, st._repo_dbl)
  check("recent memory restarts at pill 2", st._repo_last_seen_tick == NOW + 150, st._repo_last_seen_tick)
end

print("4b. shells 20: pill 1, refuel, pill 2")
do
  LOG = {}
  BASE = { 5, { mx = 104, my = 112 }, 20 }
  local st, w = state(), world()
  step(st, w, info(20), NOW)
  if HAS_PRINT2 then
    check("plan refuel", logged("plan=refuel base=#5"), "")
  end
  step(st, w, info(20), NOW + 1)
  w.pills[1].health = 0
  step(st, w, info(5), NOW + 40)
  w.pills[1].in_tank = true
  st.goal.target_id = 1
  step(st, w, info(5, 1), NOW + 60)
  check("phase refuel", st._repo_dbl and st._repo_dbl.phase == "refuel", st._repo_dbl and st._repo_dbl.phase)
  check("goal = refuel step at base #5", st.goal.kind == "refuel_at_base" and st.goal.target_id == 5
        and st.goal._repo_dbl == true, st.goal.kind)
  check("no approval during refuel", st._repo_approved_pid == nil, st._repo_approved_pid)
  check("refuel fills to full", A.gpb_refuel_shells(st) == (C.TANK_FULL_SHELLS or 40), A.gpb_refuel_shells(st))
  check("gpb_hold keeps the step", A.gpb_hold(st, { kind = "attack_tank", mx = 1, my = 1 }, 104, 112) ~= nil, "")
  -- init.lua's refuel release ends the step
  A.gpb_end(st, w, info(40, 1), NOW + 400, "full")
  check("step ended: goal none", st.goal.kind == "none" and st.goal._repo_dbl == nil, st.goal.kind)
  step(st, w, info(40, 1), NOW + 401)
  check("then phase p2 with approval pill 2", st._repo_dbl and st._repo_dbl.phase == "p2"
        and st._repo_approved_pid == 2, st._repo_approved_pid)
end

print("4c. no base: the pair becomes a single")
do
  LOG = {}
  local st, w = state(), world()
  step(st, w, info(40), NOW)
  step(st, w, info(40), NOW + 1)
  w.pills[1].health = 0
  step(st, w, info(10), NOW + 40)
  w.pills[1].in_tank = true
  BASE = nil
  step(st, w, info(10, 1), NOW + 60)
  check("released", st._repo_dbl == nil, st._repo_dbl)
  if HAS_PRINT2 then
    check("release log", logged("REPO_DOUBLE t=%d+ pill#1%+#2 release why=shells/no_base"), "")
  end
  check("no pill 2 approval", st._repo_approved_pid == nil, st._repo_approved_pid)
  BASE = { 5, { mx = 104, my = 112 }, 20 }
  -- no base at the OPEN: a single vote
  LOG = {}
  BASE = nil
  st = step(state(), world(), info(20), NOW)
  check("OPEN single (4-field rvo)", outbox(st, "^/info rvo 1 100 100 20$"), st._repo_outbox and st._repo_outbox[1])
  if HAS_PRINT2 then
    check("REPO_DOUBLE single why=shells", logged("REPO_DOUBLE t=%d+ pill#1 single why=shells"), "")
  end
  BASE = { 5, { mx = 104, my = 112 }, 20 }
end

-- ── 5. ballots ───────────────────────────────────────────────────────────
print("5. ballots and the fallback")
do
  local function ballot(w, knob)
    C.REPOSITION_DOUBLE = knob
    local st = { tick = NOW, phase = "mid" }
    st._repo_rx_open = { { pid = 1, mx = 100, my = 100, score = 20, from = 1, tick = NOW,
                           pid2 = 2, mx2 = 106, my2 = 108 } }
    step(st, w, info(40), NOW)
    C.REPOSITION_DOUBLE = true
    return st._repo_outbox and st._repo_outbox[1]
  end
  check("both pass: rvy 1", ballot(world(), true) == "/info rvy 1", ballot(world(), true))
  local w = world(); w.pills[2]._in_use = true
  LOG = {}
  check("pill 2 NO: rvn 1 2", ballot(w, true) == "/info rvn 1 2", ballot(w, true))
  if HAS_PRINT2 then
    check("ballot log reason=pill2:blocker", logged("cast NO on pill#1%+#2 .* reason=pill2:blocker"), "")
  end
  w = world(); w.pills[1]._in_use = true
  check("pill 1 NO: rvn 1", ballot(w, true) == "/info rvn 1", ballot(w, true))
  w = world(); w.pills[2]._in_use = true
  check("knob off voter: pill 1 only, rvy 1", ballot(w, false) == "/info rvy 1", ballot(w, false))
  -- our own pair pill proposed by an ally: NO double_held
  local st = { tick = NOW, phase = "mid", _repo_dbl = { p1 = 7, p2 = 2, phase = "p2" } }
  st._repo_rx_open = { { pid = 2, mx = 106, my = 108, score = 20, from = 1, tick = NOW } }
  step(st, world(), info(40), NOW)
  check("ally proposes our pill 2: NO double_held", st._repo_outbox[1] == "/info rvn 2", st._repo_outbox[1])

  -- proposer: a NO on pill 2 only fails the pair, single on pill 1 opens now
  LOG = {}
  st, w = state(), world()
  step(st, w, info(40), NOW)
  st._repo_rx_votes = { [1] = { pid = 1, no = true, tick = NOW, no2 = 2 } }
  step(st, w, info(40), NOW + 1)
  check("pair failed, no fail cooldown", st._repo_fail_tick == nil, st._repo_fail_tick)
  check("rvr 1 0 sent", outbox(st, "^/info rvr 1 0$"), "")
  check("single vote on pill 1 opened same pass", outbox(st, "^/info rvo 1 100 100 20$")
        and st._repo_my_vote and st._repo_my_vote.pid == 1 and st._repo_my_vote.pid2 == nil, "")
  if HAS_PRINT2 then
    check("REPO_DOUBLE single why=vote", logged("REPO_DOUBLE t=%d+ pill#1 single why=vote"), "")
  end
  -- a NO on pill 1 fails as before
  st, w = state(), world()
  step(st, w, info(40), NOW)
  st._repo_rx_votes = { [1] = { pid = 1, no = true, tick = NOW } }
  step(st, w, info(40), NOW + 1)
  check("pill 1 NO: fail cooldown", st._repo_fail_tick == NOW + 1, st._repo_fail_tick)
  check("pill 1 NO: no new vote", st._repo_my_vote == nil, "")
end

-- ── 6. knob off ──────────────────────────────────────────────────────────
print("6. knob off = old behaviour")
do
  C.REPOSITION_DOUBLE = false
  LOG = {}
  local st, w = state(), world()
  step(st, w, info(40), NOW)
  check("4-field rvo", outbox(st, "^/info rvo 1 100 100 20$"), st._repo_outbox and st._repo_outbox[1])
  check("no REPO_DOUBLE line", logged("REPO_DOUBLE") == nil, logged("REPO_DOUBLE"))
  step(st, w, info(40), NOW + 1)
  check("pass: single approval, no pair", st._repo_approved_pid == 1 and st._repo_dbl == nil, "")
  local in_use = A.gpb_team({ goal = { kind = "none" }, _repo_dbl = { phase = "p2" } }, world(), info(40, 1), NOW)
  check("GPB team count: no pair count", in_use == 0, in_use)
  C.REPOSITION_DOUBLE = true
end

-- ── 7. GPB team cap and goals.lua ────────────────────────────────────────
print("7. GPB team cap, goals.lua")
do
  local in_use = A.gpb_team({ goal = { kind = "none" }, _repo_dbl = { phase = "p2" } }, world(), info(40, 1), NOW)
  check("pair: pill 1 in the tank in use", in_use == 1, in_use)
  in_use = A.gpb_team({ goal = { kind = "none" }, _repo_dbl = { phase = "p2" } }, world(), info(40, 2), NOW)
  check("pair: both pills in the tank in use", in_use == 2, in_use)
  in_use = A.gpb_team({ goal = { kind = "none" }, _repo_dbl = { phase = "p1" } }, world(), info(40, 0), NOW)
  check("phase p1: none", in_use == 0, in_use)

  local eval_repo = G._POOL_EVALUATORS[10]
  local function repo(phase, shells, cooldown, goal)
    local w = world()
    w.pills[1].in_tank, w.pills[1].health = true, 0
    local st = { tick = NOW, perc = { enemy_tanks = {} }, phase = "mid",
                 goal = goal or { kind = "capture_pill", reposition = true, target_id = 1, mx = 100, my = 100 },
                 _repo_approved_pid = (phase == "p2") and 2 or nil,
                 _repo_dbl = { p1 = 1, p2 = 2, phase = phase, carried0 = 0 },
                 _reposition_cooldown_tick = cooldown and (NOW - 10) or nil }
    local inf = info(shells, 1)
    inf.allies, inf.player_bots = 0, 0
    return eval_repo(st, w, inf, 100, 103, false, shells, false)
  end
  local r = repo("p2", 40, true)
  check("p2: pill 2 bid, no cooldown reject", r and r._reject == nil and r.goal.target_id == 2,
        r and (r._reject or r.goal.target_id))
  -- C.REPOSITION_HANDOFF_ON_DEFEND: the LOCK row also pays the travel to the pill.
  local lock_exp = (C.PILL_REPOSITION_LOCK_COST or 30)
    + (C.REPOSITION_HANDOFF_ON_DEFEND and G.repo_pill_travel({}, 2, world().pills[2], false) or 0)
  check("p2: lock cost", r and r.cost == lock_exp, r and r.cost)
  r = repo("p2", 12, false)
  check("p2: 12 shells >= pill 2 health 15? no -> low_ammo", r and r._reject == "low_ammo", r and r._reject)
  r = repo("p2", 15, false)
  check("p2: 15 shells = pill 2 health: no low_ammo", r and r._reject == nil, r and r._reject)
  r = repo("pickup", 40, false)
  check("pickup, pill 1 capture goal: finishing_swap", r and r._reject == "finishing_swap", r and r._reject)
  r = repo("pickup", 40, false, { kind = "none", mx = 0, my = 0 })
  check("pickup, other goal: double_wait", r and r._reject == "double_wait", r and r._reject)
  r = repo("refuel", 40, false, { kind = "refuel_at_base", mx = 104, my = 112, _repo_dbl = true })
  check("refuel: double_wait", r and r._reject == "double_wait", r and r._reject)
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
