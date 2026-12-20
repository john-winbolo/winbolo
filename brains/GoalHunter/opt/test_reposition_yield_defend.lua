-- =========================================================================
-- test_reposition_yield_defend.lua -- standalone unit tests (2026-12-06) for
-- C.REPOSITION_HANDOFF_ON_DEFEND (bug fix, Andrew; debug session
-- 20261205_233341_2_shakedown_oil bot1 t=33447): bot1 held an approved
-- reposition of back pill #14 (LOCK 30 x influence 0.5 = 15) while the
-- defend alarm was ON for our pill #6 (212.5 = 107.5 + sw 30 + cmt 75). The
-- reposition won and pill #6 was lost at t=34102.
--   1. knob and presets
--   2. the LOCK row pays the bid's travel term (no alarm)
--   3. alarm on, no ally: exclude, approval kept, defend row free of hyst
--   4. alarm on, in reposition_shoot: unlock (honest bid, no influence)
--   5. carrying (pill dead / pair pill 2): unchanged
--   6. knob off: the old flat LOCK, no yield
--   7. alarm on, free nearer ally: handoff offer (/info rvh)
--   8. receiver: accept / refuse (/info rva)
--   9. holder: the answer moves or keeps the approval
--  10. receiver's pool locks on the handed pill
-- No engine: path costs and roles are stubs.
--
-- Run from this directory:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_reposition_yield_defend.lua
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
_G.cpf_dijkstra_lookup_by_kind = function() return 33 end
_G.cpf_estimate_tank_travel_ticks = function() return 50 end
_G.KIND_NORMAL = 0
_G.OBJECT_TANK = _G.OBJECT_TANK or 1
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 1
ally_state.init()
C.FOCUS_SPIKE_ENABLED = false
PP.role_of = function(p) return p._role or "back" end

local LOG = {}
_G.BRAIN_DEBUG_MODE = true
local p2mt = getmetatable(require("print2"))
p2mt.__call = function(_, s) LOG[#LOG + 1] = tostring(s) end
local function count(pat)
  local n = 0
  for _, l in ipairs(LOG) do if l:find(pat) then n = n + 1 end end
  return n
end

-- The session: pill #14 (118,145) the approved back pill, #6 (132,113)
-- alarmed, #3 another back pill. bot1 = p1 at (135,131); ally p0.
local NOW = 33447
local function pill(mx, my, hp)
  return { mx = mx, my = my, owner = "friendly", health = hp or 15, in_tank = false }
end
local function world(hp14)
  return { tick = NOW, bases = {},
           pills = { [14] = pill(118, 145, hp14), [6] = pill(132, 113), [3] = pill(121, 133) } }
end
local function tank_obj(pn, mx, my, hostile)
  return { type = OBJECT_TANK, idnum = pn, info = hostile and OBJECT_HOSTILE or 0,
           x = mx * 256 + 128, y = my * 256 + 128 }
end
local function info(o)
  return { player_number = o.pn or 1, man_status = C.LGM_INTANK, inboat = false,
           shells = o.shells or 20, armour = o.armour or 40, carried_pills = o.carried or 0, trees = 8,
           players = {}, tankx = (o.tx or 135) * 256 + 128, tanky = (o.ty or 131) * 256 + 128,
           allies = 0, player_bots = 0, objects = o.objects or {} }
end
local function repos_goal(sub)
  return { kind = "capture_pill", reposition = true, target_id = 14, mx = 118, my = 145,
           substate = sub or "approach" }
end
local function alarm(st, ids)
  local list = {}
  for _, id in ipairs(ids) do list[#list + 1] = { id = id, mx = 0, my = 0, cost = 141 } end
  st._alarm_sup = { tick = NOW, list = list }
end
local function slate(pn, kv)
  ally_state.set_info(pn, NOW, kv)
end

-- o: alarm (list of pill ids), goal, hp14, dbl, objects, knob
local eval_repo = G._POOL_EVALUATORS[10]
local function repo(o)
  local w = world(o.hp14)
  local st = { tick = NOW, perc = { enemy_tanks = {} }, phase = "mid",
               goal = o.goal or repos_goal(), goal_set_tick = NOW - 2000,
               _repo_approved_pid = 14,
               _repo_dbl = o.dbl and { p1 = 3, p2 = 14, phase = "p2", carried0 = 0 } or nil,
               _repo_handoff_in = o.handoff_in }
  if o.approved == false then st._repo_approved_pid = nil end
  if o.alarm then alarm(st, o.alarm) end
  local inf = info({ objects = o.objects, pn = o.pn, tx = o.tx, ty = o.ty })
  return eval_repo(st, w, inf, 135, 131, false, inf.shells, false), st
end

local LOCK = C.PILL_REPOSITION_LOCK_COST or 30

-- ── 1. knob ──────────────────────────────────────────────────────────────
print("1. knob and presets")
check("REPOSITION_HANDOFF_ON_DEFEND default true", C.REPOSITION_HANDOFF_ON_DEFEND == true,
      C.REPOSITION_HANDOFF_ON_DEFEND)
check("PRESETS.mast = false", C.PRESETS.mast.REPOSITION_HANDOFF_ON_DEFEND == false,
      C.PRESETS.mast.REPOSITION_HANDOFF_ON_DEFEND)
check("PRESETS.keel = false", C.PRESETS.keel.REPOSITION_HANDOFF_ON_DEFEND == false,
      C.PRESETS.keel.REPOSITION_HANDOFF_ON_DEFEND)
local PR = require("pool_render")
local named = false
for _, n in ipairs(PR.C_NAMES) do if n == "REPOSITION_HANDOFF_ON_DEFEND" then named = true end end
check("in pool_render C_NAMES", named, named)

-- ── 2. lock + travel ─────────────────────────────────────────────────────
print("2. LOCK row pays the bid's travel (no alarm)")
do
  LOG = {}
  local r, st = repo({})
  local c = G.repo_pill_cand(st, 14)
  check("cand row for #14 with travel", c and c.travel and c.travel > 0, c and c.travel)
  check("no reject", r and r._reject == nil, r and r._reject)
  check("cost = LOCK + travel", r and c and math.abs(r.cost - (LOCK + c.travel)) < 1e-6,
        r and r.cost)
  check("no REPO_YIELD_DEFEND without an alarm", count("REPO_YIELD_DEFEND") == 0, count("REPO_YIELD_DEFEND"))
  -- An alarm only on the reposition pill itself is not "another" pill.
  r = repo({ alarm = { 14 } })
  check("alarm on #14 itself: no yield", r and r._reject == nil, r and r._reject)
end

-- ── 3. exclude ───────────────────────────────────────────────────────────
print("3. alarm on #6, no ally: exclude")
do
  LOG = {}
  local r, st = repo({ alarm = { 6 } })
  check("reject defend_exclude", r and r._reject == "defend_exclude", r and r._reject)
  check("approval kept", st._repo_approved_pid == 14, st._repo_approved_pid)
  if HAS_PRINT2 then
    check("REPO_YIELD_DEFEND logged",
          count("^REPO_YIELD_DEFEND t=33447 repo_pid=14 defend_pid=6 action=exclude") == 1,
          LOG[#LOG])
  end
  check("defend row free of hysteresis", G.repo_yield_row(st) == true, G.repo_yield_row(st))
  -- Next finalize without a yield: the stash tick moves on, the row pays again.
  st._alarm_sup = { tick = NOW + 50, list = {} }
  check("stale yield: defend row pays", G.repo_yield_row(st) == false, G.repo_yield_row(st))
  -- An approved move we are not on yet (goal elsewhere): excluded, but the
  -- defend row pays its normal hysteresis (no reposition commitment to drop).
  r, st = repo({ alarm = { 6 }, goal = { kind = "attack_pill", target_id = 10, mx = 111, my = 133 } })
  check("approved, not our goal: excluded", r and r._reject == "defend_exclude", r and r._reject)
  check("  defend row: normal hysteresis", G.repo_yield_row(st) == false, G.repo_yield_row(st))
  -- A BID (no approval) is not touched.
  r = repo({ alarm = { 6 }, approved = false, goal = { kind = "none", mx = 0, my = 0 } })
  check("bid: no yield", r and r._reject ~= "defend_exclude", r and r._reject)
end

-- ── 4. unlock ────────────────────────────────────────────────────────────
print("4. alarm on, in reposition_shoot, no ally: unlock")
do
  LOG = {}
  local r, st = repo({ alarm = { 6 }, goal = repos_goal("reposition_shoot") })
  local c = G.repo_pill_cand(st, 14)
  check("no reject", r and r._reject == nil, r and r._reject)
  check("cost = honest bid total", r and c and math.abs(r.cost - math.max(1, c.score)) < 1e-6,
        r and r.cost)
  check("goal skips influence", r and r.goal._repo_yield_unlock == true, r and r.goal._repo_yield_unlock)
  if HAS_PRINT2 then
    check("action=unlock logged", count("action=unlock") == 1, count("action=unlock"))
  end
end

-- ── 5. carrying ──────────────────────────────────────────────────────────
print("5. carrying: unchanged")
do
  LOG = {}
  -- Pair pill 2 with pill 1 in our tank.
  local r = repo({ alarm = { 6 }, dbl = true })
  check("pair p2: no yield", r and r._reject ~= "defend_exclude" and r._reject ~= "defend_handoff",
        r and r._reject)
  -- The pill is dead on the ground (pickup pending), goal held: finishing_swap.
  r = repo({ alarm = { 6 }, hp14 = 0 })
  check("dead pill, goal held: finishing_swap", r and r._reject == "finishing_swap", r and r._reject)
  check("no REPO_YIELD_DEFEND", count("REPO_YIELD_DEFEND") == 0, count("REPO_YIELD_DEFEND"))
  check("repo_yield_defend(carrying) = nil",
        G.repo_yield_defend({ tick = NOW }, world(), info({}), 14, world().pills[14], true) == nil, "")
end

-- ── 6. knob off ──────────────────────────────────────────────────────────
print("6. knob off: old flat LOCK")
do
  C.REPOSITION_HANDOFF_ON_DEFEND = false
  LOG = {}
  local r, st = repo({ alarm = { 6 } })
  check("no reject", r and r._reject == nil, r and r._reject)
  check("cost = flat LOCK", r and r.cost == LOCK, r and r.cost)
  check("no REPO_YIELD_DEFEND", count("REPO_YIELD_DEFEND") == 0, count("REPO_YIELD_DEFEND"))
  check("defend row pays", G.repo_yield_row(st) == false, G.repo_yield_row(st))
  C.REPOSITION_HANDOFF_ON_DEFEND = true
end

-- ── 7. handoff offer ─────────────────────────────────────────────────────
print("7. alarm on, free ally nearer #14: handoff")
do
  -- p0 at (126,133) on attack_pill #10 approach (the session), 14.4 from #14;
  -- p1 at (135,131), 22.0.
  ally_state.init()
  slate(0, { goal = "attack_pill", sub = "approach", target = "10", role = "s" })
  LOG = {}
  local r, st = repo({ alarm = { 6 }, objects = { tank_obj(0, 126, 133), tank_obj(3, 120, 140, true) } })
  check("reject defend_handoff", r and r._reject == "defend_handoff", r and r._reject)
  check("rvh queued", st._repo_outbox and st._repo_outbox[1] == "/info rvh 14 0",
        st._repo_outbox and st._repo_outbox[1])
  if HAS_PRINT2 then
    check("REPO_HANDOFF offer logged",
          count("^REPO_HANDOFF t=33447 pid=14 from=p1 to=p0 why=defend#6 dist_from=22%.0 dist_to=14%.4 st=offer") == 1,
          LOG[1])
  end
  check("approval still ours until the answer", st._repo_approved_pid == 14, st._repo_approved_pid)
  -- Busy ally (defend_pill): no handoff, exclude.
  ally_state.init()
  slate(0, { goal = "defend_pill", target = "2" })
  r = repo({ alarm = { 6 }, objects = { tank_obj(0, 126, 133) } })
  check("busy ally: exclude", r and r._reject == "defend_exclude", r and r._reject)
  -- Low ally: exclude.
  ally_state.init()
  slate(0, { goal = "attack_pill", sub = "approach", low = "1" })
  r = repo({ alarm = { 6 }, objects = { tank_obj(0, 126, 133) } })
  check("low ally: exclude", r and r._reject == "defend_exclude", r and r._reject)
  -- Shooting ally: exclude.
  ally_state.init()
  slate(0, { goal = "attack_pill", sub = "shoot_pill" })
  r = repo({ alarm = { 6 }, objects = { tank_obj(0, 126, 133) } })
  check("ally shooting a pill: exclude", r and r._reject == "defend_exclude", r and r._reject)
  -- Free ally but farther from #14 than us: exclude.
  ally_state.init()
  slate(0, { goal = "attack_pill", sub = "approach" })
  r = repo({ alarm = { 6 }, objects = { tank_obj(0, 140, 110) } })
  check("farther ally: exclude", r and r._reject == "defend_exclude", r and r._reject)
  -- No slate (silent ally): exclude.
  ally_state.init()
  r = repo({ alarm = { 6 }, objects = { tank_obj(0, 126, 133) } })
  check("ally with no slate: exclude", r and r._reject == "defend_exclude", r and r._reject)
end

-- ── 8. receiver ──────────────────────────────────────────────────────────
print("8. receiver answers")
local function recv(o)
  local st = { tick = NOW + 3, perc = { enemy_tanks = {} }, phase = "mid",
               goal = o.goal or { kind = "attack_pill", target_id = 10, mx = 111, my = 133,
                                  substate = "approach" },
               _repo_rx_ho = { { pid = 14, to = o.to or 0, from = 1, tick = NOW + 2 } } }
  local inf = info({ pn = 0, tx = 126, ty = 133, shells = o.shells or 40, carried = o.carried or 1 })
  LOG = {}
  RV.update(st, world(), inf, NOW + 3)
  return st
end
do
  ally_state.init()
  local st = recv({})
  check("free, 1 carried: takes the approval", st._repo_approved_pid == 14, st._repo_approved_pid)
  check("  marked handed in", st._repo_handoff_in == 14, st._repo_handoff_in)
  local sent = false
  for _, m in ipairs(st._repo_outbox or {}) do if m == "/info rva 14 1" then sent = true end end
  check("  rva 14 1 queued", sent, st._repo_outbox and table.concat(st._repo_outbox, ";"))
  if HAS_PRINT2 then
    check("  REPO_HANDOFF accept logged", count("REPO_HANDOFF t=33450 pid=14 from=p1 to=p0 st=accept") == 1,
          LOG[1])
  end
  st = recv({ goal = { kind = "defend_pill", target_id = 2, mx = 0, my = 0, alarm = true } })
  check("defending: refuses", st._repo_approved_pid == nil, st._repo_approved_pid)
  sent = false
  for _, m in ipairs(st._repo_outbox or {}) do if m == "/info rva 14 0" then sent = true end end
  check("  rva 14 0 queued", sent, st._repo_outbox and table.concat(st._repo_outbox, ";"))
  st = recv({ shells = 10 })
  check("10 shells: refuses (cannot carry)", st._repo_approved_pid == nil, st._repo_approved_pid)
  st = recv({ carried = 2 })
  check("2 carried: refuses", st._repo_approved_pid == nil, st._repo_approved_pid)
  st = recv({ to = 2 })
  check("offer to another ally: ignored", st._repo_approved_pid == nil and not st._repo_outbox,
        st._repo_approved_pid)
  C.REPOSITION_HANDOFF_ON_DEFEND = false
  st = recv({})
  check("knob off: refuses", st._repo_approved_pid == nil, st._repo_approved_pid)
  C.REPOSITION_HANDOFF_ON_DEFEND = true
end

-- ── 9. holder gets the answer ────────────────────────────────────────────
print("9. holder: the answer")
do
  local function holder(ok)
    local st = { tick = NOW + 5, perc = { enemy_tanks = {} }, phase = "mid", goal = repos_goal(),
                 _repo_approved_pid = 14, _reposition_lock_tick = NOW - 100,
                 _repo_ho = { pid = 14, to = 0, tick = NOW, dpid = 6, refused = {} },
                 _repo_rx_hoa = { { pid = 14, ok = ok, from = 0, tick = NOW + 4 } } }
    LOG = {}
    RV.update(st, world(), info({}), NOW + 5)
    return st
  end
  local st = holder(true)
  check("accepted: our approval dropped", st._repo_approved_pid == nil, st._repo_approved_pid)
  check("  lock released", st._reposition_lock_tick == nil, st._reposition_lock_tick)
  if HAS_PRINT2 then
    check("  REPO_HANDOFF accepted logged", count("REPO_HANDOFF t=33452 pid=14 from=p1 to=p0 why=defend#6 st=accepted") == 1,
          LOG[1])
  end
  st = holder(false)
  check("refused: approval kept", st._repo_approved_pid == 14, st._repo_approved_pid)
  check("  p0 not asked again", st._repo_ho.refused[0] == true and st._repo_ho.to == nil,
        st._repo_ho.to)
  -- A refused ally is skipped by the next offer.
  ally_state.init()
  slate(0, { goal = "attack_pill", sub = "approach" })
  local w = world()
  local to = RV.handoff_offer(st, w, info({ objects = { tank_obj(0, 126, 133) } }), 14, w.pills[14], 6)
  check("  re-offer skips p0", to == nil, to)
  -- No answer within the vote window + 30: the ally counts as refused.
  local st2 = { tick = NOW + 100, _repo_ho = { pid = 14, to = 0, tick = NOW, dpid = 6, refused = {} } }
  to = RV.handoff_offer(st2, w, info({ objects = { tank_obj(0, 126, 133) } }), 14, w.pills[14], 6)
  check("  no answer: p0 dropped", to == nil and st2._repo_ho.refused[0] == true, to)
end

-- ── 10. receiver's pool ──────────────────────────────────────────────────
print("10. receiver's pool locks on the handed pill")
do
  ally_state.init()
  -- p0's own best candidate is #3 (closer, same role); the handed approval is #14.
  local r, st = repo({ pn = 0, tx = 126, ty = 133, handoff_in = 14,
                       goal = { kind = "attack_pill", target_id = 10, mx = 111, my = 133,
                                substate = "approach" } })
  check("row on #14", r and r.goal.target_id == 14, r and r.goal.target_id)
  check("approved (not a bid)", r and r.goal.awaiting_vote == false, r and r.goal.awaiting_vote)
  local c = G.repo_pill_cand(st, 14)
  check("cost = LOCK + travel", r and c and math.abs(r.cost - (LOCK + c.travel)) < 1e-6, r and r.cost)
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
