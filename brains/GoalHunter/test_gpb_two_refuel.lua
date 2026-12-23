-- =========================================================================
-- test_gpb_two_refuel.lua -- standalone unit tests (2026-12-05) for the
-- GET_PILL_BLOCKERS changes Andrew approved on 2026-12-05:
--   A. GPB_REFUEL_FIRST: "no_shells" with a usable base -> refuel step, then
--      the take resumes and GET_PILL_BLOCKERS decides once more.
--   B. REPOS_NO_INTERRUPT_REFUEL: a reposition bid is rejected while we
--      refuel with shells below the pill's health + SHELL_RESERVE.
--   C. GPB_TWO_WITH_REFUEL: 2 blockers when cap, pill2, fuel (trip <= 40)
--      and front checks pass; else 1.
-- The world is like debug session 20261205_145101_2_shakedown_bcb bot1
-- t=44398-44419: tank (117,122) with 21 shells, target #3 (124,111) 14 hp,
-- our pills #8 (127,122) and #4 (127,120), our base #5 (127,125).
-- No engine: roles, position scores and path costs are stubs.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_gpb_two_refuel.lua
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

-- Roles: p._role (default back). PP.counts reads M.role_of too.
PP.role_of = function(p) return p._role or "back" end
-- Position score stub: SCORE[pid] (lower = worse placed = picked first).
local SCORE = { [8] = -100, [4] = -50, [13] = 0 }
local real_pos_terms = G.reposition_pos_terms
G.reposition_pos_terms = function(state, world, pid, p, ...)
  if SCORE[pid] then return SCORE[pid] end
  return 50
end

local NOW = 44405
local ME  = 1
local KNOBS = { "GET_PILL_BLOCKERS", "GPB_RANGE_TANK_OR_TARGET", "GPB_SOLO_BLITZ", "GPB_TEAM_CAP",
                "GPB_REFUEL_FIRST", "GPB_TWO_WITH_REFUEL", "REPOS_NO_INTERRUPT_REFUEL" }
local saved = {}
for _, k in ipairs(KNOBS) do saved[k] = C[k] end
local function knobs(on)
  for _, k in ipairs(KNOBS) do C[k] = on end
end

local function pill(mx, my, owner, hp, role)
  return { mx = mx, my = my, owner = owner, health = hp or 15, _role = role }
end
local function info_at(mx, my, shells, carried)
  return { tankx = mx * 256 + 128, tanky = my * 256 + 128,
           carried_pills = carried or 0, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, shells = shells, trees = 20, mines = 0, player_number = ME }
end
-- The 44405 world. o: hp (our pill health), p4 = {mx,my}, no13, front
-- (#8 / #4 front, fillers back), fillers (count, default 7: 10 team pills),
-- base = false (none) or {mx,my}.
local function w44405(o)
  o = o or {}
  local hp = o.hp or 15
  local ps = {}
  ps[3]  = pill(124, 111, "hostile", 14)
  ps[8]  = pill(127, 122, "friendly", hp, o.front and "front" or nil)
  local p4 = o.p4 or { 127, 120 }
  ps[4]  = pill(p4[1], p4[2], "friendly", hp, o.front and "front" or nil)
  if not o.no13 then ps[13] = pill(129, 121, "friendly", 15, "front") end
  local nf = o.fillers or 7
  if o.no13 then nf = nf + 1 end
  for i = 1, nf do
    ps[100 + i] = pill(200 + i * 3, 200, "friendly", 15, (not o.front) and "front" or nil)
  end
  local bases = {}
  if o.base ~= false then
    local b = o.base or { 127, 125 }
    bases[5] = { mx = b[1], my = b[2], owner = "friendly",
                 obs_shells = 43, obs_armour = 65, obs_tick = NOW - 356 }
  end
  return { pills = ps, bases = bases }
end
local function take_goal()
  return { kind = "attack_pill", target_id = 3, mx = 124, my = 111,
           substate = "plan_position", _is_ppt = true, _shield_scan = {} }
end
local function new_state(goal)
  return { tick = NOW, perc = { enemy_tanks = {} }, goal = goal }
end
-- Capture GPB_PLAN / GPB_REFUEL / GET_PILL_BLOCKERS lines.
local LOG = {}
_G.BRAIN_DEBUG_MODE = true
local p2mt = getmetatable(require("print2"))
local real_call = p2mt.__call
p2mt.__call = function(_, s)
  if type(s) == "string" and (s:find("^GPB_") or s:find("^GET_PILL_BLOCKERS")) then
    LOG[#LOG + 1] = s
  end
end
local function find_log(pat)
  for i = #LOG, 1, -1 do
    if LOG[i]:find(pat, 1, true) then return LOG[i] end
  end
  return nil
end
local function plan_line() return find_log("GPB_PLAN") or "" end
local function field(line, name)
  return line:match(" " .. name .. "=([^ ]+)")
end

knobs(true)

-- ── 1. the 44405 world: n=2, base #5, trip <= 40 ─────────────────────────
print("1. 44405 world")
do
  LOG = {}
  local w = w44405()
  local goal = take_goal()
  local st = new_state(goal)
  local info = info_at(117, 122, 21, 0)
  local started = A.gpb_start(st, w, info, goal, NOW)
  local pl = plan_line()
  print("     " .. pl)
  local trip = tonumber(field(pl, "trip") or "999")
  check("fetch starts", started == true and st._gpb ~= nil)
  if HAS_PRINT2 then
    check("GPB_PLAN n=2 why=ok", field(pl, "n") == "2" and field(pl, "why") == "ok", pl)
    check("base=#5", field(pl, "base") == "#5", field(pl, "base"))
    check("trip <= 40 (#4 -> #5 -> #3 = 5 + 14.3)", trip <= 40 and math.abs(trip - 19.3) < 0.1, trip)
    check("pill2_d = 2.0 (#8 to #4)", field(pl, "pill2_d") == "2.0", field(pl, "pill2_d"))
  end
  check("first fetch is #8", goal.kind == "capture_pill" and goal.target_id == 8
        and goal._for_take == 3, goal.target_id)
  check("plan holds #4 as pill 2", st._gpb.plan_n == 2 and st._gpb.p2.pid == 4)
  -- Pickup of #8: 21 - 15 = 6 shells, too few for #4 (15) -> 1 blocker,
  -- refuel per A at #5 (rerun).
  w.pills[8].in_tank, w.pills[8].owner_player = true, ME
  info = info_at(127, 123, 6, 1)
  A.gpb_tick(st, w, info, NOW + 300)
  check("p2 short of shells: refuel step at #5", goal.kind == "refuel_at_base"
        and goal.target_id == 5 and goal._for_take == 3 and st._gpb and st._gpb.phase == "refuel",
        goal.kind)
  check("fallback refuel reruns GPB", st._gpb and st._gpb.rerun == true)
  if HAS_PRINT2 then
    check("GPB_REFUEL start why=fallback", (find_log("GPB_REFUEL") or ""):find("start why=fallback", 1, true),
          find_log("GPB_REFUEL"))
  end
  check("init.lua shell goal during the step = 40", A.gpb_refuel_shells(st) == 40,
        A.gpb_refuel_shells(st))
  -- the step holds against an ordinary replan winner
  check("replan hold keeps the step", A.gpb_hold(st, { kind = "attack_pill", mx = 1, my = 1 }, 127, 125))
  -- team: held carried pill + a fetch still to come (rerun)
  local iu = A.gpb_team(st, w, info, NOW + 310)
  check("team in_use during a rerun refuel = 2 (1 held + 1 to come)", iu == 2, iu)
  -- Not full yet: goes on.
  info = info_at(127, 125, 30, 1)
  A.gpb_tick(st, w, info, NOW + 500)
  check("30 shells: the step goes on", st._gpb ~= nil and goal.kind == "refuel_at_base")
  info = info_at(127, 125, 40, 1)
  A.gpb_tick(st, w, info, NOW + 600)
  check("full: the take resumes on #3", st._gpb == nil and goal.kind == "attack_pill"
        and goal.target_id == 3 and goal.substate == "plan_position" and goal._gpb_resume == true)
  check("GPB decides once more (_gpb_done cleared)", goal._gpb_done == nil)
  if HAS_PRINT2 then
    check("GPB_REFUEL end result=refueled", (find_log("GPB_REFUEL") or ""):find("end result=refueled", 1, true),
          find_log("GPB_REFUEL"))
  end
  -- The rerun: carry 1, 40 shells -> fetch #4 (n=1, cap room 1).
  -- (plan_position runs the shield scan again before GPB decides)
  goal._is_ppt, goal._shield_scan = true, {}
  started = A.gpb_start(st, w, info, goal, NOW + 610)
  pl = plan_line()
  print("     " .. pl)
  if HAS_PRINT2 then
    check("rerun: fetch #4 with n=1 (why=cap)", started == true and goal.kind == "capture_pill"
          and goal.target_id == 4 and field(pl, "n") == "1" and field(pl, "why") == "cap", pl)
  end
  -- a further decision on the same take waits a minute
end

-- ── 2. full 2-pill sequence (enough shells for both) ─────────────────────
print("2. full 2-pill sequence")
do
  LOG = {}
  local w = w44405({ hp = 10 })
  local goal = take_goal()
  local st = new_state(goal)
  local info = info_at(117, 122, 40, 0)
  A.gpb_start(st, w, info, goal, NOW)
  if HAS_PRINT2 then
    check("n=2, fetch #8", field(plan_line(), "n") == "2" and goal.target_id == 8, plan_line())
  end
  w.pills[8].in_tank, w.pills[8].owner_player = true, ME
  info = info_at(127, 123, 30, 1)
  A.gpb_tick(st, w, info, NOW + 200)
  if HAS_PRINT2 then
    check("after #8: fetch #4", goal.kind == "capture_pill" and goal.target_id == 4
          and find_log("result=next"), goal.target_id)
  end
  w.pills[4].in_tank, w.pills[4].owner_player = true, ME
  info = info_at(127, 121, 20, 2)
  A.gpb_tick(st, w, info, NOW + 400)
  check("after #4: refuel step at #5, no rerun", goal.kind == "refuel_at_base"
        and goal.target_id == 5 and st._gpb.rerun == nil, goal.kind)
  local iu = A.gpb_team(st, w, info, NOW + 410)
  check("team in_use = 2 held, no fetch counted", iu == 2, iu)
  info = info_at(127, 125, 40, 2)
  A.gpb_tick(st, w, info, NOW + 700)
  check("full: the take resumes with _gpb_done", goal.kind == "attack_pill" and goal._gpb_done == true
        and goal._gpb_resume == true)
  -- init.lua's refuel release path ends the step the same way
  LOG = {}
  goal = take_goal(); st = new_state(goal)
  st._gpb = { tid = 3, phase = "refuel", fg = goal, sh_goal = 40, start = NOW, tmx = 124, tmy = 111 }
  goal.kind = "refuel_at_base"; goal._for_take = 3; goal.target_id = 5
  A.gpb_end(st, w, info, NOW + 10, "base_dry")
  check("base_dry (init.lua): the take resumes", goal.kind == "attack_pill" and st._gpb == nil)
end

-- ── 3. checks that give n=1 ──────────────────────────────────────────────
print("3. n=1 cases")
do
  local function run(o, shells, carried)
    LOG = {}
    local w = w44405(o)
    local goal = take_goal()
    local st = new_state(goal)
    local started = A.gpb_start(st, w, info_at(117, 122, shells, carried or 0), goal, NOW)
    local pl = plan_line()
    print("     " .. pl)
    return started, pl, st, goal
  end
  -- far 2nd pill: #4 at (115,113): 15.0 from #8; #13 gone.
  local started, pl, st, goal = run({ p4 = { 115, 113 }, no13 = true }, 21)
  if HAS_PRINT2 then
    check("far 2nd pill: n=1 why=pill2 (refuel first: 21 shells)",
          field(pl, "n") == "1" and field(pl, "why") == "pill2" and field(pl, "step") == "refuel_first"
          and goal.kind == "refuel_at_base", pl)
  end
  started, pl = run({ p4 = { 115, 113 }, no13 = true }, 40)
  if HAS_PRINT2 then
    check("far 2nd pill, 40 shells: n=1 fetch", field(pl, "n") == "1" and field(pl, "step") == "fetch", pl)
  end
  -- no usable base
  started, pl, st, goal = run({ base = false }, 40)
  if HAS_PRINT2 then
    check("no base: n=1 why=no_base, fetch #8", field(pl, "n") == "1" and field(pl, "why") == "no_base"
          and goal.target_id == 8, pl)
  end
  -- trip > 40: base far east
  started, pl = run({ base = { 170, 125 } }, 40)
  if HAS_PRINT2 then
    check("trip > 40: n=1 why=trip", field(pl, "n") == "1" and field(pl, "why") == "trip"
          and tonumber(field(pl, "trip")) > 40, pl)
  end
  -- base in a hostile pill's fire range: #3 at (124,111), base (124,118)
  started, pl = run({ base = { 124, 118 } }, 40)
  if HAS_PRINT2 then
    check("base under a hostile pill: n=1 why=base_pill", field(pl, "n") == "1"
          and field(pl, "why") == "base_pill", pl)
  end
  -- front would drop below target - 1
  started, pl = run({ front = true }, 40)
  local tg = PP.targets(10)
  if HAS_PRINT2 then
    check(string.format("front 3 - 2 = 1 < target %d - 1: n=1 why=front", tg.front),
          field(pl, "n") == "1" and field(pl, "why") == "front" and field(pl, "front") == "1/" .. tg.front, pl)
  end
  -- cap room for only 1: 7 team pills -> cap 1
  started, pl, st = run({ fillers = 4 }, 40)
  if HAS_PRINT2 then
    check("cap room 1: n=1 why=cap, left 1", field(pl, "n") == "1" and field(pl, "why") == "cap"
          and st._gpb and st._gpb.left == 1, pl)
  end
  -- we carry 1 already
  started, pl = run({}, 40, 1)
  if HAS_PRINT2 then
    check("carrying 1: n=1 why=cap", field(pl, "n") == "1" and field(pl, "why") == "cap", pl)
  end
  -- 2 pills but shells < pill 1's health: no first step -> 1 / refuel first
  started, pl, st, goal = run({}, 12)
  if HAS_PRINT2 then
    check("12 shells: why=shells_p1, refuel first", field(pl, "why") == "shells_p1"
          and field(pl, "step") == "refuel_first" and goal.kind == "refuel_at_base", pl)
  end
end

-- ── 4. A: refuel first ───────────────────────────────────────────────────
print("4. refuel first (A)")
do
  C.GPB_TWO_WITH_REFUEL = false
  LOG = {}
  local w = w44405()
  local goal = take_goal()
  local st = new_state(goal)
  local info = info_at(117, 122, 21, 0)
  local started = A.gpb_start(st, w, info, goal, NOW)
  local pl = plan_line()
  print("     " .. pl)
  if HAS_PRINT2 then
    check("no_shells + base: refuel step at #5", started == true and goal.kind == "refuel_at_base"
          and goal.target_id == 5 and field(pl, "step") == "refuel_first" and field(pl, "n") == "1", pl)
    check("old skip line kept", find_log("skip=no_shells") ~= nil)
  end
  check("team in_use 1 (a fetch may follow)", A.gpb_team(st, w, info, NOW) == 1)
  info = info_at(127, 125, 40, 0)
  A.gpb_tick(st, w, info, NOW + 400)
  check("refueled: take resumes, GPB again", goal.kind == "attack_pill" and goal._gpb_done == nil
        and goal.target_id == 3)
  goal._is_ppt, goal._shield_scan = true, {}
  started = A.gpb_start(st, w, info, goal, NOW + 410)
  check("rerun: fetch #8 (40 - 15 >= 14)", started == true and goal.target_id == 8
        and goal.kind == "capture_pill")
  -- rerun still short: no second refuel
  LOG = {}
  goal = take_goal(); st = new_state(goal)
  st._gpb_memo = { tid = 3, tick = NOW, after_refuel = true }
  started = A.gpb_start(st, w, info_at(127, 125, 25, 0), goal, NOW + 20)
  if HAS_PRINT2 then
    check("rerun short of shells: skip, no second refuel", started == false and goal.kind == "attack_pill"
          and field(plan_line(), "n") == "0", plan_line())
  end
  -- no usable base: the old skip
  LOG = {}
  goal = take_goal(); st = new_state(goal)
  started = A.gpb_start(st, w44405({ base = false }), info_at(117, 122, 21, 0), goal, NOW)
  if HAS_PRINT2 then
    check("no base: skip, n=0 why=no_shells/no_base", started == false
          and field(plan_line(), "why") == "no_shells/no_base", plan_line())
  end
  -- a hostile base pill-range / stock rule: base with 5 fresh shells
  LOG = {}
  local wl = w44405(); wl.bases[5].obs_shells = 5
  goal = take_goal(); st = new_state(goal)
  started = A.gpb_start(st, wl, info_at(117, 122, 21, 0), goal, NOW)
  if HAS_PRINT2 then
    check("base stock too low: skip why=no_shells/base_stock", started == false
          and field(plan_line(), "why") == "no_shells/base_stock", plan_line())
  end
  -- preempted refuel step: no resume
  goal = take_goal(); st = new_state(goal)
  A.gpb_start(st, w, info_at(117, 122, 21, 0), goal, NOW)
  st.goal = { kind = "flee_to_base", mx = 1, my = 1 }
  A.gpb_tick(st, w, info_at(117, 122, 21, 0), NOW + 5)
  check("preempted step ends, new goal kept", st._gpb == nil and st.goal.kind == "flee_to_base")
  -- timeout resumes the take
  goal = take_goal(); st = new_state(goal)
  A.gpb_start(st, w, info_at(117, 122, 21, 0), goal, NOW)
  A.gpb_tick(st, w, info_at(117, 122, 21, 0), NOW + C.GPB_REFUEL_TIMEOUT_TICKS + 1)
  if HAS_PRINT2 then
    check("refuel timeout: take resumes", st._gpb == nil and goal.kind == "attack_pill"
          and find_log("end result=refuel_timeout"))
  end
  C.GPB_TWO_WITH_REFUEL = true
end

-- ── 5. B: reposition vs refuel ───────────────────────────────────────────
print("5. reposition vs refuel (B)")
do
  local eval_repo = G._POOL_EVALUATORS[10]
  local function repo(goal_kind, shells, hp)
    local w = { pills = { [8] = pill(127, 122, "friendly", hp) }, bases = {} }
    local st = { tick = NOW, perc = { enemy_tanks = {} }, phase = "mid",
                 goal = goal_kind and { kind = goal_kind, mx = 127, my = 125 } or nil,
                 _repo_approved_pid = 8 }
    local info = info_at(127, 125, shells, 0)
    info.allies, info.player_bots = 0, 0
    local r = eval_repo(st, w, info, 127, 125, false, shells, false)
    return r and r._reject
  end
  local res = C.SHELL_RESERVE
  check("SHELL_RESERVE is 0 today", res == 0, res)
  -- With today's reserve 0, pill health <= 15 and low_ammo below 15 shells,
  -- the new reject cannot fire; show it with a reserve of 5.
  C.SHELL_RESERVE = 5
  check("refuelling, 17 < 15 + 5: low_shells_refuel", repo("refuel_at_base", 17, 15) == "low_shells_refuel",
        repo("refuel_at_base", 17, 15))
  check("refuelling, 20 >= 20: no B reject", repo("refuel_at_base", 20, 15) ~= "low_shells_refuel",
        repo("refuel_at_base", 20, 15))
  check("not refuelling, 17: no B reject", repo("defend_pill", 17, 15) ~= "low_shells_refuel",
        repo("defend_pill", 17, 15))
  C.REPOS_NO_INTERRUPT_REFUEL = false
  check("knob off: no B reject", repo("refuel_at_base", 17, 15) ~= "low_shells_refuel",
        repo("refuel_at_base", 17, 15))
  C.REPOS_NO_INTERRUPT_REFUEL = true
  C.SHELL_RESERVE = res
  check("reserve 0: 17 shells vs a 15 hp pill passes (the t=44197 case)",
        repo("refuel_at_base", 17, 15) ~= "low_shells_refuel", repo("refuel_at_base", 17, 15))
end

-- ── 6. knobs off = old behaviour ─────────────────────────────────────────
print("6. knobs off")
do
  C.GPB_REFUEL_FIRST, C.GPB_TWO_WITH_REFUEL = false, false
  LOG = {}
  local goal = take_goal()
  local st = new_state(goal)
  local started = A.gpb_start(st, w44405(), info_at(117, 122, 21, 0), goal, NOW)
  if HAS_PRINT2 then
    check("21 shells: skip=no_shells, goal kept", started == false and goal.kind == "attack_pill"
          and find_log("skip=no_shells"))
  end
  check("no GPB_PLAN line", find_log("GPB_PLAN") == nil)
  LOG = {}
  goal = take_goal(); st = new_state(goal)
  started = A.gpb_start(st, w44405({ hp = 10 }), info_at(117, 122, 40, 0), goal, NOW)
  check("40 shells: fetch #8 as before, left 2", started == true and goal.target_id == 8
        and st._gpb.left == 2 and st._gpb.plan_n == 1)
  knobs(true)
end

-- ── 7. presets ───────────────────────────────────────────────────────────
print("7. presets")
for _, k in ipairs({ "GPB_REFUEL_FIRST", "GPB_TWO_WITH_REFUEL", "REPOS_NO_INTERRUPT_REFUEL" }) do
  check("HELM default " .. k .. " = true", saved[k] == true, saved[k])
  check("PRESETS.mast." .. k .. " = false", C.PRESETS.mast[k] == false, C.PRESETS.mast[k])
  check("PRESETS.keel." .. k .. " = false", C.PRESETS.keel[k] == false, C.PRESETS.keel[k])
end
check("GPB_TWO_REFUEL_TRIP_TILES = 40", C.GPB_TWO_REFUEL_TRIP_TILES == 40, C.GPB_TWO_REFUEL_TRIP_TILES)

for k, v in pairs(saved) do C[k] = v end
G.reposition_pos_terms = real_pos_terms
p2mt.__call = real_call
print(string.format("%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
