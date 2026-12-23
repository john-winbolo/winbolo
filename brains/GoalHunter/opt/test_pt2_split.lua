-- =========================================================================
-- test_pt2_split.lua -- standalone unit tests (2026-11-21, F2) for
-- PT2_AFTER_SCAN_SPLIT: pt2_attack.split_get / split_step / split_done, v2
-- after the shield scan in parts over brain ticks.
--
--   * parity: the split run gives the same answer as after_scan in one go
--     (master on and master off with the debug log);
--   * a budget kill in v1's tick, in each v2 part and in finish: the plan
--     marker stays, the part runs again, the answer is the same;
--   * the same part killed SHIELD_SCAN_BLACKLIST_TRIES times: v1's plan;
--   * every kill case ends with a plan set (v1's or v2's), never neither;
--   * the PT2_AFTER_SCAN_MAX_TICKS work-tick maximum;
--   * stale runs are dropped and start again; too many drops keep v1.
--
-- The tick driver below does what attack.lua's deferred shield scan does,
-- in the same order: split_get, v1 (unless the run holds v1's result),
-- split_step, then goal._shield_scan set and the pending flag cleared.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_pt2_split.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end
-- PT2_DBL_NO_CROSS_INFLUENCE reads the influence map: 0 here (no front)
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end

if math.atan2 then
  local _atan1, _atan2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _atan1(y) else return _atan2(y, x) end end
end

local C   = require("constants")
-- PT2_DBL_STANDOFF_CLEAR_SHOT (2026-12-20): off here. This file tests the
-- split run's timing and parity; its group-3 chain plan shoots aim 4 past
-- partner pill (125,121) from the exact point only, so the knob would drop
-- it. test_pt2_dbl_so_clear_shot.lua tests the knob.
C.PT2_DBL_STANDOFF_CLEAR_SHOT = false
-- These checks test the old debug path (the side-by-side v2 run, keep_all,
-- v1 first, the tank-reach STAY log): BRAIN_DEBUG_NO_FEEDBACK off.
C.BRAIN_DEBUG_NO_FEEDBACK = false
-- the old (work budget) rules; the time rules have their own section
C.PT2_SLICE_BY_TIME = false
-- these tests stub pilltake_v2_old: run the old evaluator (pt2_eval)
C.PT2_EVALUATOR = "old"
-- the step 5 knobs have their own section; the sections before it run
-- the old rules
C.PT2_SLICE_MARGIN_FROM_MISS = false
C.PT2_SPLIT_HEALTH_REFRESH = false
C.PT2_SPLIT_DROP_NO_GIVEUP = false
C.PT2_SPLIT_FIRST = false
local U   = require("util")
local cpf = require("cpathfinder")
local SH  = require("shadow")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

-- ── The map (test_pt2_attack.lua's stand-ins) ────────────────────────────
local terrain = {}
local function sq(mx, my) return my * 256 + mx end
U.ttype      = function(mx, my) return terrain[sq(mx, my)] or C.T_GRASS end
U.ttype_peek = U.ttype
U.base_tile_stops_tank_shell = function() return false end
cpf.SHOT_TANK = cpf.SHOT_TANK or 0
cpf.SHOT_PILL = cpf.SHOT_PILL or 1
cpf.lgm_travel_ticks_map = function(omx, omy, mx, my)
  if U.is_water(U.ttype(mx, my)) then return -1 end
  return 10
end
local _pts = {}
cpf.simulate_shot = function(ox, oy, tx, ty, kind)
  ox, oy = math.floor(ox + 0.5), math.floor(oy + 0.5)
  tx, ty = math.floor(tx + 0.5), math.floor(ty + 0.5)
  local angle, len
  if kind == cpf.SHOT_PILL then angle, len = SH.calc_angle(ox, oy, tx, ty), SH.PILL_FIRE_LEN
  else angle, len = SH.tank_angle(ox, oy, tx, ty), SH.TANK_FIRE_LEN end
  local out, last = {}, -1
  local function add(x, y)
    local mx, my = math.floor(x / 256), math.floor(y / 256)
    local k = sq(mx, my)
    if k ~= last then last = k; out[#out + 1] = { mx = mx, my = my } end
  end
  add(ox, oy)
  local xa, ya = SH.calc_distance(angle, SH.SHELL_SPEED)
  add(ox + SH.SHELL_START_ADD * xa, oy + SH.SHELL_START_ADD * ya)
  local pts, n = SH.shell_points(ox, oy, angle, len, _pts)
  for t = 1, n do add(pts[2 * t - 1], pts[2 * t]) end
  return out
end
cpf.KIND_NORMAL = cpf.KIND_NORMAL or 0
local HOME = { 128.5, 134.5 }
cpf.dijkstra_lookup_by_kind = function(kind, mx, my)
  local dx, dy = mx + 0.5 - HOME[1], my + 0.5 - HOME[2]
  return math.sqrt(dx * dx + dy * dy)
end
cpf.estimate_cost = function() return 1e9 end

local lines = {}
package.loaded["print2"] = setmetatable({}, { __call = function(_, s) lines[#lines + 1] = s end })
local function find_line(pat, from)
  for i = from or 1, #lines do if lines[i]:find(pat) then return lines[i] end end
  return nil
end

_G.gh_shield = nil
package.loaded["attack_shield"] = nil
local S   = require("attack_shield")
local V2  = require("pilltake_v2_old")
local PA  = require("pt2_attack")

local PMX, PMY = 128, 120
-- The target and a group: extra pills in pill range of it, so the run has
-- parts past the target's own evaluate.
local GROUP = { { 131, 120 }, { 125, 121 }, { 129, 117 }, { 126, 118 }, { 130, 122 }, { 127, 123 } }
local function make_world(n_group)
  local target = { mx = PMX, my = PMY, owner = "hostile", health = 15 }
  local pills, pill_at = { [1] = target }, { [sq(PMX, PMY)] = { { id = 1, pill = target } } }
  for i = 1, n_group or 0 do
    local g = GROUP[i]
    local p = { mx = g[1], my = g[2], owner = "hostile", health = 15 }
    pills[i + 1] = p
    pill_at[sq(g[1], g[2])] = { { id = i + 1, pill = p } }
  end
  return { pills = pills, pill_at = pill_at, bases = {}, base_at = {} }, target
end

local function spots()
  local out = {}
  for deg = 0, 315, 45 do out[#out + 1] = { deg = deg, has_los = true, _adj_score = 1 } end
  return out
end

local function v1_scan(world, pill)
  local R = C.PPT_STANDOFF or 7.0
  local cx, cy = PMX + 0.5, PMY + 0.5 + R
  return S.scan(pill, world, math.floor(cx), math.floor(cy), 180, cx, cy, R, false, 40, nil, nil, 0)
end

local INFO = { tankx = 128 * 256, tanky = 134 * 256, armour = 40 }
local KEY = "k1"

local ARGS_NPB = 0   -- the PT2_STANDOFF_FIRST_BLOCKER section sets 1
local function args(goal, world, pill, sscan, now, state)
  return { state = state or {}, goal = goal, info = INFO, world = world, pill = pill, sscan = sscan,
           no_builder = false, npb = ARGS_NPB, radius = C.PPT_STANDOFF or 7.0, now = now }
end

-- Deep equality; functions count as equal (closures are new each run).
local function deep_eq(a, b, seen)
  if type(a) ~= type(b) then return false end
  if type(a) == "function" then return true end
  if type(a) ~= "table" then
    if type(a) == "number" and a ~= a and b ~= b then return true end
    return a == b
  end
  if a == b then return true end
  seen = seen or {}
  if seen[a] == b then return true end
  seen[a] = b
  for k, v in pairs(a) do if not deep_eq(v, b[k], seen) then return false end end
  for k in pairs(b) do if a[k] == nil then return false end end
  return true
end

-- One brain tick of attack.lua's deferred shield scan. v1 is shield.scan;
-- env.kill_v1 > 0 kills it (and counts down). Returns "idle", "wait",
-- "set", or "killed" (a budget kill unwound the think).
local function tick(env)
  local goal = env.goal
  if not goal._shield_scan_pending then return "idle" end
  local ok, r = pcall(function()
    local sp = PA.split_get(goal, env.pill, env.key or KEY, env.now)
    local sscan
    if sp then
      sscan = sp.sscan
    else
      if (env.kill_v1 or 0) > 0 then env.kill_v1 = env.kill_v1 - 1; error("tick_budget_exceeded (v1)", 0) end
      sscan = env.v1
      env.v1_runs = (env.v1_runs or 0) + 1
    end
    local out, ready = PA.split_step(sp, args(goal, env.world, env.pill, sscan, env.now, env.state), env.key or KEY)
    if not ready then return "wait" end
    goal._shield_scan = out
    goal._shield_scan_pending = nil
    PA.split_done(goal)
    return "set"
  end)
  env.now = env.now + 1
  if ok then return r end
  if tostring(r):find("tick_budget_exceeded", 1, true) then return "killed" end
  error(r, 0)
end

-- Runs ticks until the plan is set (or 40 ticks). Returns the tick results.
local function run(env)
  local res = {}
  for _ = 1, 40 do
    local r = tick(env)
    res[#res + 1] = r
    if r == "set" or r == "idle" then break end
  end
  return res
end

-- GOAL_BLITZ: the goals below are a blitz of 2+ tanks (attack.lua sets
-- _blitz and _pt2_blitz2); "cmdr_alone": _blitz with no second tank yet.
local GOAL_BLITZ = false
local function blitz_marks(goal)
  if GOAL_BLITZ then goal._blitz = true; goal._pt2_blitz2 = (GOAL_BLITZ == true) or nil end
  return goal
end

local function new_env(n_group, now)
  local world, pill = make_world(n_group)
  local env = { world = world, pill = pill, now = now or 100, state = {} }
  env.goal = blitz_marks({ scan_spots = spots(), _is_ppt = true, target_id = 1, mx = PMX, my = PMY,
               _shield_scan_pending = true })
  env.v1 = v1_scan(world, pill)
  return env
end

-- The one-go answer, as after_scan gives it on tick now.
local function one_go(n_group, now)
  local world, pill = make_world(n_group)
  local goal = blitz_marks({ scan_spots = spots(), _is_ppt = true, target_id = 1, mx = PMX, my = PMY })
  local v1 = v1_scan(world, pill)
  local out = PA.after_scan(args(goal, world, pill, v1, now))
  return out, goal, v1
end

-- A budget kill at the n-th call of fn (module tbl, field name); once by
-- default, times = how many calls in a row from the n-th.
local function kill_at(tbl, name, n, times)
  local real, calls, left = tbl[name], 0, times or 1
  tbl[name] = function(...)
    calls = calls + 1
    if calls >= n and left > 0 then left = left - 1; error("tick_budget_exceeded (test)", 0) end
    return real(...)
  end
  return function() tbl[name] = real end
end

local function count(t, v) local n = 0; for _, x in ipairs(t) do if x == v then n = n + 1 end end; return n end

C.PT2_AFTER_SCAN_SPLIT = true
C.PT2_AFTER_SCAN_MAX_TICKS = 5
-- the packed rule first; the PT2_SPLIT_ONE_PART_PER_TICK section turns it on
C.PT2_SPLIT_ONE_PART_PER_TICK = false
_G.brain = { targetMs = 0 }        -- no target: every part may run at once

-- ── parity ───────────────────────────────────────────────────────────────
for _, mode in ipairs({ "master on", "master off, debug log" }) do
  print("== parity, " .. mode)
  C.PILLTAKE_V2_EVALUATOR = (mode == "master on")
  _G.BRAIN_DEBUG_MODE = (mode ~= "master on"); _G._PRINT2_ENABLED = _G.BRAIN_DEBUG_MODE
  for _, ng in ipairs({ 0, 3 }) do
    local env = new_env(ng, 100)
    local res = run(env)
    -- plan tick 100 runs v1 only; part 0 runs on tick 101: one go on 101
    local ref, rgoal, rv1 = one_go(ng, 101)
    local out = env.goal._shield_scan
    check(string.format("group %d: plan tick waits, then set", ng), res[1] == "wait" and res[#res] == "set", table.concat(res, ","))
    check(string.format("group %d: v1 ran once", ng), env.v1_runs == 1, env.v1_runs)
    if mode == "master on" then
      check(string.format("group %d: v2 answer (pt2)", ng), out and out.pt2 == true, out and out.pt2)
      check(string.format("group %d: same answer as one go", ng), deep_eq(out, ref), out)
      check(string.format("group %d: same goal._pt2", ng), deep_eq(env.goal._pt2, rgoal._pt2), env.goal._pt2)
    else
      check(string.format("group %d: v1 answer kept (same table)", ng), out == env.v1, out)
      check(string.format("group %d: goal._pt2 not set", ng), env.goal._pt2 == nil, env.goal._pt2)
    end
    check(string.format("group %d: run closed", ng), env.goal._pt2_split == nil, env.goal._pt2_split)
    check(string.format("group %d: pending cleared", ng), env.goal._shield_scan_pending == nil, env.goal._shield_scan_pending)
  end
end
_G.BRAIN_DEBUG_MODE = true; _G._PRINT2_ENABLED = true
C.PILLTAKE_V2_EVALUATOR = true

-- The opt copy strips the debug log lines: LOGS false, the line checks
-- are skipped there and PA.last_run / PA.last_drop are checked alone.
local LOGS
print("== PT2_SPLIT line")
do
  local n0 = #lines + 1
  local env = new_env(3, 100)
  run(env)
  local l = find_line("^PT2_SPLIT ", n0)
  LOGS = l ~= nil
  print("    " .. tostring(l or "(no log lines: opt copy)"))
  if LOGS then
    check("PT2_SPLIT line with parts, ms, ticks", l:find("ms=[%d.,]+ total_ms=") and l:find("work_ticks=1"), l)
  end
  local r = PA.last_run
  check("parts = build_inp + target + 3 group pills", r and r.parts == 5, r and r.parts)
  check("1 work tick, no kills", r and r.work == 1 and r.kills == 0 and not r.giveup, r and r.work)
end

-- ── budget kills ─────────────────────────────────────────────────────────
local REF3 = one_go(3, 101)

print("== kill in v1's tick")
do
  local env = new_env(3, 100)
  env.kill_v1 = 1
  local res = run(env)
  check("first tick killed, pending kept", res[1] == "killed", res[1])
  check("then plan tick, then set", res[2] == "wait" and res[#res] == "set", table.concat(res, ","))
  check("plan set", env.goal._shield_scan ~= nil, env.goal._shield_scan)
  check("v2 answer (pt2)", env.goal._shield_scan and env.goal._shield_scan.pt2 == true, nil)
end

-- part 0 = build_inp (V2.world_inp), part k >= 1 = the k-th V2.evaluate
local function kill_case(name, tbl, fname, n, times, want, ref)
  print("== " .. name)
  local env = new_env(3, 100)
  local n0 = #lines + 1
  local undo = kill_at(tbl, fname, n, times)
  local res = run(env)
  undo()
  local goal = env.goal
  check("killed ticks: " .. (times or 1), count(res, "killed") == (times or 1), table.concat(res, ","))
  check("ends with a plan set", res[#res] == "set" and goal._shield_scan ~= nil, table.concat(res, ","))
  check("pending cleared at the end only", goal._shield_scan_pending == nil, goal._shield_scan_pending)
  check("v1 ran once (kept by the run)", env.v1_runs == 1, env.v1_runs)
  if want == "v2" then
    check("same answer as one go", deep_eq(goal._shield_scan, ref or REF3), goal._shield_scan)
    local r = PA.last_run
    check("run kills=" .. (times or 1), r and r.kills == (times or 1) and not r.giveup, r and r.kills)
    if LOGS then
      local l = find_line("^PT2_SPLIT ", n0)
      check("PT2_SPLIT kills=" .. (times or 1), l and l:find("kills=" .. (times or 1), 1, true), l)
    end
  else
    check("v1's plan kept (same table)", goal._shield_scan == env.v1, goal._shield_scan)
    check("goal._pt2 cleared", goal._pt2 == nil, goal._pt2)
    check("gave up, why=kills", PA.last_run and PA.last_run.giveup == "kills", PA.last_run and PA.last_run.giveup)
    if LOGS then
      local l = find_line("^PT2_SPLIT_GIVEUP", n0)
      print("    " .. tostring(l))
      check("PT2_SPLIT_GIVEUP why=kills", l and l:find("why=kills", 1, true), l)
    end
  end
  return env, res
end

-- part 0 killed on tick 101 runs again on 102: the inputs are 102's
kill_case("kill in part 0 (build_inp)", V2, "world_inp", 1, 1, "v2", (one_go(3, 102)))
for k = 1, 4 do
  kill_case(string.format("kill in part %d (evaluate %d)", k, k), V2, "evaluate", k, 1, "v2")
end
kill_case("kill in finish", V2, "to_scan_result", 1, 1, "v2")

-- the marker after a kill in a middle part
print("== marker after a kill in part 2")
do
  local env = new_env(3, 100)
  check("plan tick waits", tick(env) == "wait", nil)
  local undo = kill_at(V2, "evaluate", 2)
  local r = tick(env)
  undo()
  local sp = env.goal._pt2_split
  check("tick killed", r == "killed", r)
  check("pending kept", env.goal._shield_scan_pending == true, env.goal._shield_scan_pending)
  check("run kept, part 2 marked", sp and sp.in_part == 2, sp and sp.in_part)
  check("parts 0 and 1 kept", sp and sp.n == 2, sp and sp.n)
  check("no plan yet, no v2 chain", env.goal._shield_scan == nil, env.goal._shield_scan)
  local res = run(env)
  check("next tick runs part 2 again and sets the plan", res[1] == "set", table.concat(res, ","))
  check("same answer as one go", deep_eq(env.goal._shield_scan, REF3), nil)
end

print("== repeated kills: give up to v1")
kill_case("part 0 killed twice", V2, "world_inp", 1, 2, "v1")
kill_case("part 3 killed twice", V2, "evaluate", 3, 2, "v1")
kill_case("finish killed twice", V2, "to_scan_result", 1, 2, "v1")
do
  -- one kill in each of two parts: no give up, the v2 answer
  print("== one kill in part 1 and one in part 3")
  local env = new_env(3, 100)
  local real, calls = V2.evaluate, 0
  V2.evaluate = function(...)
    calls = calls + 1
    if calls == 1 or calls == 4 then error("tick_budget_exceeded (test)", 0) end
    return real(...)
  end
  local res = run(env)
  V2.evaluate = real
  check("two killed ticks", count(res, "killed") == 2, table.concat(res, ","))
  check("v2 answer, same as one go", deep_eq(env.goal._shield_scan, REF3), nil)
end
do
  -- a v2 error (not a budget kill): v1's plan, as after_scan
  print("== v2 error in a part")
  local env = new_env(3, 100)
  local real = V2.evaluate
  V2.evaluate = function() error("test fault") end
  local res = run(env)
  V2.evaluate = real
  check("plan set, v1's", res[#res] == "set" and env.goal._shield_scan == env.v1, table.concat(res, ","))
end

-- ── the work-tick maximum ────────────────────────────────────────────────
print("== PT2_AFTER_SCAN_MAX_TICKS")
do
  -- no room for extra parts: a think already far over the target
  _G.brain = { targetMs = 12 }
  local env = new_env(6, 100)
  env.state._think_t0_us = -1e12
  local n0 = #lines + 1
  local res = run(env)
  if LOGS then print("    " .. tostring(find_line("^PT2_SPLIT ", n0))) end
  local wt = PA.last_run and PA.last_run.work
  local parts = PA.last_run and PA.last_run.parts
  check("8 parts (build_inp, target, 6 group pills)", parts == 8, parts)
  check("done in 5 work ticks", wt == 5, wt)
  check("plan tick + 5 ticks", #res == 6 and res[6] == "set", table.concat(res, ","))
  check("same answer as one go", deep_eq(env.goal._shield_scan, (one_go(6, 101))), nil)
  -- with kills: a killed tick is not a work tick
  local env2 = new_env(6, 100)
  env2.state._think_t0_us = -1e12
  local undo = kill_at(V2, "evaluate", 3)
  local res2 = run(env2)
  undo()
  check("one kill: still 5 work ticks", PA.last_run.work == 5 and PA.last_run.kills == 1, PA.last_run.work)
  check("one kill: 1 more tick", #res2 == 7 and res2[7] == "set", table.concat(res2, ","))
  C.PT2_AFTER_SCAN_MAX_TICKS = 2
  local env3 = new_env(6, 100)
  env3.state._think_t0_us = -1e12
  run(env3)
  check("max 2: done in 2 work ticks", PA.last_run.work == 2, PA.last_run.work)
  C.PT2_AFTER_SCAN_MAX_TICKS = 5
  _G.brain = { targetMs = 0 }
  local env4 = new_env(6, 100)
  run(env4)
  check("room for all: 1 work tick", PA.last_run.work == 1, PA.last_run.work)
end

-- ── stale runs ───────────────────────────────────────────────────────────
print("== stale: a group pill's health changes")
do
  _G.brain = { targetMs = 12 }
  local env = new_env(3, 100)
  env.state._think_t0_us = -1e12
  local n0 = #lines + 1
  check("plan tick", tick(env) == "wait", nil)
  check("part 0", tick(env) == "wait", nil)
  env.world.pills[3].health = 10
  local res = run(env)
  if LOGS then print("    " .. tostring(find_line("^PT2_SPLIT_DROP", n0))) end
  check("dropped, why=pill", PA.last_drop == "pill", PA.last_drop)
  check("v1 ran again", env.v1_runs == 2, env.v1_runs)
  check("plan set", res[#res] == "set" and env.goal._shield_scan ~= nil, table.concat(res, ","))
  _G.brain = { targetMs = 0 }
end
print("== stale: key, target owner, age")
do
  local env = new_env(3, 100)
  tick(env)
  check("other key: dropped", PA.split_get(env.goal, env.pill, "k2", env.now) == nil, nil)
  local env2 = new_env(3, 100)
  tick(env2)
  env2.pill.owner = "ours"
  check("owner change: dropped", PA.split_get(env2.goal, env2.pill, KEY, env2.now) == nil, nil)
  local env3 = new_env(3, 100)
  tick(env3)
  check("too old: dropped", PA.split_get(env3.goal, env3.pill, KEY, 100 + (C.SHIELD_SCAN_CACHE_TICKS or 25) + 1) == nil, nil)
  local env4 = new_env(3, 100)
  tick(env4)
  env4.goal.target_id = 9
  check("target switch: dropped", PA.split_get(env4.goal, env4.pill, KEY, env4.now) == nil, nil)
end
print("== drops in a row: give up to v1")
do
  local env = new_env(3, 100)
  local n0 = #lines + 1
  for _ = 1, C.SHIELD_SCAN_BLACKLIST_TRIES or 2 do
    tick(env)                                  -- the plan tick opens a run
    env.world.pills[2].health = env.world.pills[2].health - 1
    _G.brain = { targetMs = 12 }; env.state._think_t0_us = -1e12
    tick(env)                                  -- part 0 snapshots the pills
    env.world.pills[2].health = env.world.pills[2].health - 1
  end
  local res = run(env)
  _G.brain = { targetMs = 0 }
  if LOGS then print("    " .. tostring(find_line("^PT2_SPLIT_GIVEUP", n0))) end
  check("give up, why=drops", PA.last_run and PA.last_run.giveup == "drops", PA.last_run and PA.last_run.giveup)
  check("v1's plan set", res[#res] == "set" and env.goal._shield_scan == env.v1, table.concat(res, ","))
end

-- ── one heavy part per work tick ─────────────────────────────────────────
print("== PT2_SPLIT_ONE_PART_PER_TICK")
do
  C.PT2_SPLIT_ONE_PART_PER_TICK = true
  -- the ticks each v2 evaluate (a heavy part) ran on
  local function per_tick(env)
    local real, at = V2.evaluate, {}
    V2.evaluate = function(...)
      at[env.now] = (at[env.now] or 0) + 1
      return real(...)
    end
    local res = run(env)
    V2.evaluate = real
    local most = 0
    for _, n in pairs(at) do if n > most then most = n end end
    return res, at, most
  end
  for _, tgt in ipairs({ 0, 12 }) do
    _G.brain = { targetMs = tgt }
    for _, ng in ipairs({ 0, 3, 6 }) do
      local env = new_env(ng, 100)
      local res, at, most = per_tick(env)
      local name = string.format("target %d, group %d: ", tgt, ng)
      local parts = PA.last_run and PA.last_run.parts
      check(name .. "parts", parts == ng + 2, parts)
      check(name .. "one evaluate a tick at most", most == 1, most)
      check(name .. "part 0 and part 1 on the first work tick", at[101] == 1, at[101])
      check(name .. "work ticks = parts - 1", PA.last_run.work == ng + 1, PA.last_run.work)
      check(name .. "plan tick + work ticks", #res == ng + 2 and res[#res] == "set", table.concat(res, ","))
      check(name .. "same answer as one go", deep_eq(env.goal._shield_scan, (one_go(ng, 101))), nil)
    end
  end
  -- a kill: the killed part runs again on the next tick, still one a tick
  _G.brain = { targetMs = 0 }
  local env = new_env(3, 100)
  local undo = kill_at(V2, "evaluate", 2)
  local res = run(env)
  undo()
  check("one kill: 4 work ticks, 1 kill", PA.last_run.work == 4 and PA.last_run.kills == 1, PA.last_run.work)
  check("one kill: 1 more tick", #res == 6 and res[6] == "set", table.concat(res, ","))
  check("one kill: same answer as one go", deep_eq(env.goal._shield_scan, REF3), nil)
  C.PT2_SPLIT_ONE_PART_PER_TICK = false
end

-- ── PT2_V2_SPLIT: one v2 evaluate over up to PT2_V2_SPLIT_TICKS ticks ───
print("== PT2_V2_SPLIT")
do
  local NV = require("pilltake_v2")
  C.PT2_EVALUATOR = "v2"
  C.PT2_SPLIT_ONE_PART_PER_TICK = true
  _G.brain = { targetMs = 0 }
  -- the slicer with a small budget, so each evaluate takes several slices
  local real_slicer = NV.slicer
  local slices, kill_unit = 0, nil
  NV.slicer = function(inp, ticks, yield)
    local s = real_slicer(inp, ticks, yield)
    s.budget = 3   -- work units (P1b weights): several slices per evaluate
    local units, fn = 0, s.fn
    s.fn = function(...)
      units = units + 1
      if kill_unit and units == kill_unit then kill_unit = nil; error("tick_budget_exceeded (slice)", 0) end
      local before = s.slices
      local wu, _, fin = ...
      local r = fn(wu, nil, fin)   -- the fixed budget, not the estimate
      if s.slices ~= before then slices = slices + 1 end
      return r
    end
    return s
  end
  for _, ng in ipairs({ 0, 3 }) do
    C.PT2_V2_SPLIT = false
    local env0 = new_env(ng, 100)
    local res0 = run(env0)
    local work0 = PA.last_run and PA.last_run.work
    C.PT2_V2_SPLIT = true
    slices = 0
    local env = new_env(ng, 100)
    local res = run(env)
    local name = string.format("v2, group %d: ", ng)
    check(name .. "set", res[#res] == "set", table.concat(res, ","))
    check(name .. "v2 answer (pt2)", env.goal._shield_scan and env.goal._shield_scan.pt2 == true, nil)
    check(name .. "same answer as the evaluate in one tick", deep_eq(env.goal._shield_scan, env0.goal._shield_scan), nil)
    check(name .. "same goal._pt2", deep_eq(env.goal._pt2, env0.goal._pt2), nil)
    check(name .. "the evaluates were sliced", slices > 0, slices)
    check(name .. "more work ticks than one part a tick", PA.last_run.work > work0, PA.last_run.work)
    check(name .. "at most 5 ticks a part", PA.last_run.work <= 5 * (PA.last_run.parts - 1), PA.last_run.work)
    -- a budget kill in a later slice: the part runs again from its start
    kill_unit = 5
    local envk = new_env(ng, 100)
    local resk = run(envk)
    check(name .. "kill in a slice: set", resk[#resk] == "set", table.concat(resk, ","))
    check(name .. "kill in a slice: 1 kill", PA.last_run.kills == 1, PA.last_run.kills)
    check(name .. "kill in a slice: same answer", deep_eq(envk.goal._shield_scan, env0.goal._shield_scan), nil)
    kill_unit = nil
  end
  NV.slicer = real_slicer
  C.PT2_V2_SPLIT = true
  C.PT2_SPLIT_ONE_PART_PER_TICK = false
  C.PT2_EVALUATOR = "old"
end

-- ── PT2_SLICE_BY_TIME: each slice stops at the "split" deadline ─────────
print("== PT2_SLICE_BY_TIME")
do
  local NV = require("pilltake_v2")
  local PD = require("pt2_dbl")
  C.PT2_EVALUATOR = "v2"
  local o_cache, o_free = C.SHIELD_SCAN_CACHE_TICKS, C.PT2_SLICE_MIN_FREE_MS
  local clk = rawget(_G, "clock_us") or function() return math.floor(os.clock() * 1e6) end
  -- dl: "past" (the deadline is long gone) or "far" (no stop)
  local function set_dl(env, dl)
    local now = clk()
    env.state._think_t0_us = dl == "past" and now - 1e9 or now
    env.state._v2_tgt_us = 1e9
    _G.brain = { targetMs = 1e6 }
  end
  local function run_to(env, dl, max)
    local res = {}
    for _ = 1, max or 100000 do
      set_dl(env, dl)
      local r = tick(env)
      res[#res + 1] = r
      if r == "set" or r == "idle" then break end
    end
    return res
  end
  for _, ng in ipairs({ 0, 3 }) do
    local name = string.format("time, group %d: ", ng)
    -- the reference: the old rules, no target (every part in one tick)
    C.PT2_SLICE_BY_TIME = false
    _G.brain = { targetMs = 0 }
    local env0 = new_env(ng, 100)
    run(env0)
    C.PT2_SLICE_BY_TIME = true
    -- deadline far: one tick does it all
    local envf = new_env(ng, 100)
    local resf = run_to(envf, "far")
    check(name .. "deadline far: plan tick + 1 work tick", #resf == 2 and resf[2] == "set", table.concat(resf, ","))
    check(name .. "deadline far: same answer", deep_eq(envf.goal._shield_scan, env0.goal._shield_scan), nil)
    -- deadline past, start rule open: each resume passes one stop point and
    -- stops at the next (the progress rule); the stale rules alone end a run
    C.SHIELD_SCAN_CACHE_TICKS = 1e9
    C.PT2_SLICE_MIN_FREE_MS = -1e12
    local envp = new_env(ng, 100)
    local resp = run_to(envp, "past")
    check(name .. "deadline past: set", resp[#resp] == "set", #resp)
    check(name .. "deadline past: many slices", #resp > 2 * (PA.last_run.parts or 0), #resp)
    check(name .. "deadline past: same answer as one call", deep_eq(envp.goal._shield_scan, env0.goal._shield_scan), nil)
    check(name .. "deadline past: same goal._pt2", deep_eq(envp.goal._pt2, env0.goal._pt2), nil)
    check(name .. "no GIVEUP", PA.last_run.giveup == nil, PA.last_run.giveup)
    -- deadline past at the part's start (start rule): the part waits, state kept
    C.PT2_SLICE_MIN_FREE_MS = o_free
    local envw = new_env(ng, 100)
    run_to(envw, "far", 1)                 -- the plan tick
    local r1 = run_to(envw, "past", 3)
    local sp = envw.goal._pt2_split
    check(name .. "no free time: waits, no part run", r1[3] == "wait" and sp and sp.n == 0 and sp.co == nil,
          sp and sp.n)
    C.PT2_SLICE_MIN_FREE_MS = -1e12
    run_to(envw, "past", 6)                -- a few slices
    sp = envw.goal._pt2_split
    local n0, co0 = sp.n, sp.co
    C.PT2_SLICE_MIN_FREE_MS = o_free
    run_to(envw, "past", 2)
    check(name .. "no free time mid part: coroutine kept", sp.co == co0 and sp.n == n0, sp.n)
    local t_p0 = sp.a and sp.a.now
    local rw = run_to(envw, "far")
    -- the inputs are part 0's (anger is read on its tick): one go on that tick
    local refw = one_go(ng, t_p0)
    check(name .. "then done, same answer as one go on part 0's tick", rw[#rw] == "set"
          and deep_eq(envw.goal._shield_scan, refw), t_p0)
    -- a budget kill in a slice: the part runs again, the margin grows
    C.PT2_SLICE_MIN_FREE_MS = -1e12
    local envk = new_env(ng, 100)
    run_to(envk, "far", 1)                 -- the plan tick
    local real_slicer = NV.slicer
    local calls = 0
    NV.slicer = function(inp, ticks, yield, bt)
      local s = real_slicer(inp, ticks, yield, bt)
      local fn = s.fn
      s.fn = function(...)
        calls = calls + 1
        if calls == 5 then error("tick_budget_exceeded (slice)", 0) end
        return fn(...)
      end
      return s
    end
    local m0 = C.PT2_SLICE_MARGIN_MS
    -- the kill comes on the first heavy part's 5th stop point
    local rk = run_to(envk, "past")
    NV.slicer = real_slicer
    check(name .. "kill in a slice: set", rk[#rk] == "set", #rk)
    check(name .. "kill in a slice: 1 kill", PA.last_run.kills == 1, PA.last_run.kills)
    check(name .. "kill in a slice: same answer", deep_eq(envk.goal._shield_scan, env0.goal._shield_scan), nil)
    check(name .. "kill in a slice: margin grew", envk.state._v2_time.margin_ms > m0, envk.state._v2_time.margin_ms)
    -- two kills in the same part: no give-up; PT2_KILL_STRIDE2 runs that
    -- part again at angle step 2, and the next part has the old step
    local o_s2 = C.PT2_KILL_STRIDE2
    C.PT2_KILL_STRIDE2 = true
    local env2 = new_env(ng, 100)
    run_to(env2, "far", 1)                 -- the plan tick
    calls = 0
    local steps = {}
    NV.slicer = function(inp, ticks, yield, bt)
      steps[#steps + 1] = inp.angle_step
      local s = real_slicer(inp, ticks, yield, bt)
      local fn = s.fn
      s.fn = function(...)
        calls = calls + 1
        if calls == 5 or calls == 8 then error("tick_budget_exceeded (slice)", 0) end
        return fn(...)
      end
      return s
    end
    local r2 = run_to(env2, "past")
    NV.slicer = real_slicer
    local a0 = steps[1]
    check(name .. "2 kills: set, no GIVEUP", r2[#r2] == "set" and PA.last_run.giveup == nil, PA.last_run.giveup)
    check(name .. "2 kills: 2 kills", PA.last_run.kills == 2, PA.last_run.kills)
    check(name .. "2 kills: rerun at angle step 2", steps[3] == 2 and a0 ~= 2, table.concat(steps, ","))
    if ng > 0 then
      check(name .. "2 kills: next part back to the old step", steps[4] == a0, table.concat(steps, ","))
    end
    C.PT2_KILL_STRIDE2 = o_s2
    -- PT2_SPLIT_STATE_DROP: a "STATE" error (the map changed under a lazy
    -- point) drops the run and starts it again: no GIVEUP, no v1 plan
    if ng > 0 then
      local o_sd = C.PT2_SPLIT_STATE_DROP
      C.PT2_SPLIT_STATE_DROP = true
      local envs = new_env(ng, 100)
      run_to(envs, "far", 1)               -- the plan tick
      calls = 0
      NV.slicer = function(inp, ticks, yield, bt)
        local s = real_slicer(inp, ticks, yield, bt)
        local fn = s.fn
        s.fn = function(...)
          calls = calls + 1
          if calls == 5 then error("gh_pt2_v2: STATE a lazy point has no full record (test)", 0) end
          return fn(...)
        end
        return s
      end
      local d0 = PA.n_state_drops or 0
      local rs = run_to(envs, "past")
      NV.slicer = real_slicer
      check(name .. "state error: set, no GIVEUP", rs[#rs] == "set" and PA.last_run.giveup == nil, PA.last_run.giveup)
      check(name .. "state error: one state drop", (PA.n_state_drops or 0) == d0 + 1, PA.n_state_drops)
      check(name .. "state error: v2's plan, not v1's", envs.goal._shield_scan ~= envs.v1)
      -- knob off: the error gives v2 up, as before
      C.PT2_SPLIT_STATE_DROP = false
      local envo = new_env(ng, 100)
      run_to(envo, "far", 1)
      calls = 0
      NV.slicer = function(inp, ticks, yield, bt)
        local s = real_slicer(inp, ticks, yield, bt)
        local fn = s.fn
        s.fn = function(...)
          calls = calls + 1
          if calls == 5 then error("gh_pt2_v2: STATE a lazy point has no full record (test)", 0) end
          return fn(...)
        end
        return s
      end
      local ro = run_to(envo, "past")
      NV.slicer = real_slicer
      check(name .. "state error, knob off: GIVEUP error", PA.last_run.giveup == "error", PA.last_run.giveup)
      C.PT2_SPLIT_STATE_DROP = o_sd
    end
    C.PT2_SLICE_MIN_FREE_MS = o_free
    C.SHIELD_SCAN_CACHE_TICKS = o_cache
  end
  C.PT2_SLICE_BY_TIME = false
  C.PT2_EVALUATOR = "old"
  _G.brain = { targetMs = 0 }
  local _ = PD
end

-- ── PT2_WALL_MEMO (M1): the wall searches' memo across evaluates ─────────
print("== PT2_WALL_MEMO")
do
  local NV = require("pilltake_v2")
  C.PT2_EVALUATOR = "v2"
  local WM = NV.WM
  for _, ng in ipairs({ 0, 3 }) do
    C.PT2_WALL_MEMO = false
    local env0 = new_env(ng, 100)
    run(env0)
    C.PT2_WALL_MEMO = true
    NV.wall_memo_clear()
    local h0, m0 = WM.hits, WM.misses
    local env1 = new_env(ng, 100)
    run(env1)
    local name = string.format("memo, group %d: ", ng)
    check(name .. "first run: same answer as no memo", deep_eq(env1.goal._shield_scan, env0.goal._shield_scan), nil)
    check(name .. "first run: searches go in the memo", WM.misses > m0 and WM.n > 0, WM.n)
    local h1 = WM.hits
    local env2 = new_env(ng, 100)
    run(env2)
    check(name .. "second run: same answer", deep_eq(env2.goal._shield_scan, env0.goal._shield_scan), nil)
    check(name .. "second run: hits", WM.hits > h1, WM.hits - h1)
    check(name .. "same goal._pt2", deep_eq(env2.goal._pt2, env0.goal._pt2), nil)
    local _ = h0
  end
  -- the clears: a pill set change clears all; a goal change keeps the
  -- other goal's table
  NV.wall_memo_clear()
  local ally = false
  local P1, P2 = { mx = 10, my = 10, owner = 1 }, { mx = 12, my = 10, owner = 1 }
  local inp = { pills = { P1, P2 }, env = { is_ally = function() return ally end } }
  NV.wall_memo_check(inp, P1)
  inp._wm_t.k = { out = {} }
  WM.n = 1
  local c0 = WM.clears
  NV.wall_memo_check(inp, P2)
  check("memo: goal change keeps the first goal's table", WM.by["10,10"] and WM.by["10,10"].k ~= nil, nil)
  check("memo: goal change is no clear", WM.clears == c0, WM.clears - c0)
  NV.wall_memo_check(inp, P1)
  check("memo: back to the first goal: its table", inp._wm_t.k ~= nil, nil)
  P2.owner = 2
  NV.wall_memo_check(inp, P1)
  check("memo: owner change clears", WM.n == 0 and inp._wm_t.k == nil and WM.clears == c0 + 1, WM.n)
  inp._wm_t.k = { out = {} }
  ally = true
  NV.wall_memo_check(inp, P1)
  check("memo: ally change (team) clears", inp._wm_t.k == nil and WM.clears == c0 + 2, WM.clears - c0)
  inp._wm_t.k = { out = {} }
  P2.in_tank = true
  NV.wall_memo_check(inp, P1)
  check("memo: in tank change clears", inp._wm_t.k == nil and WM.clears == c0 + 3, WM.clears - c0)
  NV.wall_memo_clear()
  C.PT2_WALL_MEMO = false
  C.PT2_EVALUATOR = "old"
end

-- ── step 5 knobs (Nov 30) ────────────────────────────────────────────────
print("== PT2_SPLIT_HEALTH_REFRESH")
do
  C.PT2_SPLIT_HEALTH_REFRESH = true
  -- a group pill's health change in the same class (alive, not 1, no ally
  -- cover): the run is kept; the answer is a fresh run with the new health
  -- on the same (frozen) inputs
  for _, hp in ipairs({ 10, 2 }) do
    _G.brain = { targetMs = 12 }
    local env = new_env(3, 100)
    env.state._think_t0_us = -1e12
    PA.last_drop = nil
    tick(env)                                -- the plan tick
    tick(env)                                -- part 0 snapshots the pills
    env.world.pills[3].health = hp
    _G.brain = { targetMs = 0 }
    local res = run(env)
    check(string.format("health 15 to %d: run kept (no drop)", hp), PA.last_drop == nil, PA.last_drop)
    check(string.format("health 15 to %d: v1 ran once", hp), env.v1_runs == 1, env.v1_runs)
    check(string.format("health 15 to %d: plan set", hp), res[#res] == "set", table.concat(res, ","))
    local world, pill = make_world(3)
    world.pills[3].health = hp
    local goal = { scan_spots = spots(), _is_ppt = true, target_id = 1, mx = PMX, my = PMY }
    local ref = PA.after_scan(args(goal, world, pill, v1_scan(world, pill), 101))
    check(string.format("health 15 to %d: same answer as a fresh run with the new health", hp),
          deep_eq(env.goal._shield_scan, ref), nil)
    check(string.format("health 15 to %d: same goal._pt2", hp), deep_eq(env.goal._pt2, goal._pt2), nil)
  end
  -- a class change still drops: health 1 (the finish rule), dead, and an
  -- allied pill's cover (5 shots per floor(health / 5))
  local cases = {
    { "health 15 to 1", function(w) w.pills[3].health = 1 end },
    { "health 15 to 0", function(w) w.pills[3].health = 0 end },
  }
  for _, c in ipairs(cases) do
    _G.brain = { targetMs = 12 }
    local env = new_env(3, 100)
    env.state._think_t0_us = -1e12
    PA.last_drop = nil
    tick(env); tick(env)
    c[2](env.world)
    _G.brain = { targetMs = 0 }
    run(env)
    check(c[1] .. ": dropped, why=pill", PA.last_drop == "pill", PA.last_drop)
  end
  -- the class key itself
  local env = { is_ally = function(p) return p.owner == "friendly" end,
                cover_of_pill = function(p) return 5 * math.floor((p.health or 0) / 5) end }
  local k = PA._hp_class
  check("class: ally 14 and 12 the same (2 walls)", k({ owner = "friendly", health = 14 }, env)
        == k({ owner = "friendly", health = 12 }, env))
  check("class: ally 15 and 14 differ (3 to 2 walls)", k({ owner = "friendly", health = 15 }, env)
        ~= k({ owner = "friendly", health = 14 }, env))
  check("class: enemy 15 and 2 the same", k({ owner = "hostile", health = 15 }, env)
        == k({ owner = "hostile", health = 2 }, env))
  check("class: enemy 2 and 1 differ", k({ owner = "hostile", health = 2 }, env)
        ~= k({ owner = "hostile", health = 1 }, env))
  check("class: alive and dead differ", k({ owner = "hostile", health = 1 }, env)
        ~= k({ owner = "hostile", health = 0 }, env))
  -- knob off: any health change drops
  C.PT2_SPLIT_HEALTH_REFRESH = false
  _G.brain = { targetMs = 12 }
  local env2 = new_env(3, 100)
  env2.state._think_t0_us = -1e12
  PA.last_drop = nil
  tick(env2); tick(env2)
  env2.world.pills[3].health = 10
  _G.brain = { targetMs = 0 }
  run(env2)
  check("knob off: health 15 to 10 drops", PA.last_drop == "pill", PA.last_drop)
  _G.brain = { targetMs = 0 }
end

print("== PT2_SPLIT_DROP_NO_GIVEUP and PT2_SPLIT_FIRST (time mode)")
do
  C.PT2_EVALUATOR = "v2"
  C.PT2_SLICE_BY_TIME = true
  local clk = rawget(_G, "clock_us") or function() return math.floor(os.clock() * 1e6) end
  local function far(env)
    env.state._think_t0_us = clk()
    env.state._v2_tgt_us = 1e9
    _G.brain = { targetMs = 1e6 }
  end
  for _, on in ipairs({ true, false }) do
    C.PT2_SPLIT_DROP_NO_GIVEUP = on
    local env = new_env(3, 100)
    env.goal._pt2_split_drops = 5              -- past SHIELD_SCAN_BLACKLIST_TRIES
    PA.last_run = nil
    far(env)
    local r1 = tick(env)
    if on then
      check("no give-up from drops: the run starts again", r1 == "wait" and env.goal._pt2_split ~= nil, r1)
      local res = { r1 }
      for _ = 1, 50 do
        far(env)
        local r = tick(env)
        res[#res + 1] = r
        if r == "set" then break end
      end
      check("no give-up from drops: v2 plan set, no GIVEUP", res[#res] == "set" and PA.last_run
            and PA.last_run.giveup == nil, table.concat(res, ","))
    else
      check("knob off: give up, why=drops", r1 == "set" and PA.last_run and PA.last_run.giveup == "drops",
            PA.last_run and PA.last_run.giveup)
    end
  end
  C.PT2_SPLIT_DROP_NO_GIVEUP = false
  -- PT2_SPLIT_FIRST: an open run marks its tick for the shadow pump
  C.PT2_SPLIT_FIRST = true
  local env = new_env(3, 100)
  far(env); tick(env)                         -- the plan tick
  far(env); tick(env)                         -- a work tick (101)
  check("split first: open run marks its tick", env.state._pt2_split_open == 101, env.state._pt2_split_open)
  C.PT2_SPLIT_FIRST = false
  local env3 = new_env(3, 100)
  far(env3); tick(env3); far(env3); tick(env3)
  check("split first off: no mark", env3.state._pt2_split_open == nil, env3.state._pt2_split_open)
  C.PT2_SLICE_BY_TIME = false
  C.PT2_EVALUATOR = "old"
  _G.brain = { targetMs = 0 }
end

-- ── PT2_STANDOFF_FIRST_BLOCKER: no safe point with no carried pill ──────
-- Review round 4 (finding 10), Andrew 2026-12-08 "Yes it should do it
-- without the blocker": no safe point in the evaluate with no carried pill
-- (sfb why=no_safe) = no blocker search, and the take's evaluate runs again
-- as with the knob off. Stand-ins: the old evaluator with an sfb (counted),
-- and its evaluate gives no safe point while the carried pill is out.
-- Blitz takes only (Andrew 2026-12-08): this section's takes are a blitz.
print("== PT2_STANDOFF_FIRST_BLOCKER: no safe point -> the take as with the knob off")
do
  local knob0 = C.PT2_STANDOFF_FIRST_BLOCKER
  ARGS_NPB = 1
  GOAL_BLITZ = true
  local real_eval, real_sfb = V2.evaluate, V2.sfb
  local n_sfb, calls, no_safe = 0, {}, true
  V2.sfb = function(inp, res) n_sfb = n_sfb + 1; return res, { tried = {}, why = "stub" } end
  V2.evaluate = function(inp, ...)
    local r = real_eval(inp, ...)
    calls[#calls + 1] = { npb = inp.num_pill_blockers, sfb = inp.sfb_npb ~= nil }
    if inp.sfb_npb and no_safe and r then r.best = nil end
    return r
  end
  local function reset() calls = {}; n_sfb = 0 end
  local function all(f) for _, c in ipairs(calls) do if not f(c) then return false end end return #calls > 0 end
  local function some(f) for _, c in ipairs(calls) do if f(c) then return true end end return false end
  -- the knob-off references (one go)
  C.PT2_STANDOFF_FIRST_BLOCKER = false
  local REF_OFF = one_go(3, 101)
  reset()
  local REF_OFF2 = one_go(3, 102)
  check("knob off: every evaluate with the carried pill, no sfb", all(function(c) return c.npb == 1 and not c.sfb end)
        and n_sfb == 0, #calls)
  check("knob off: a v2 take", REF_OFF and REF_OFF.pt2 == true, REF_OFF and REF_OFF.pt2)
  C.PT2_STANDOFF_FIRST_BLOCKER = true
  -- one go: the second evaluate with the carried pill gives the knob-off take
  reset()
  local out1, g1 = one_go(3, 101)
  check("one go: first evaluate with no carried pill", calls[1] and calls[1].npb == 0 and calls[1].sfb, nil)
  check("one go: then the evaluate as with the knob off", some(function(c) return c.npb == 1 and not c.sfb end), #calls)
  check("one go: no blocker search (sfb not run)", n_sfb == 0, n_sfb)
  check("one go: the take goes ahead, the knob-off answer", out1 and out1.pt2 == true and deep_eq(out1, REF_OFF), out1)
  -- split: the run starts again from part 0 with no sfb_prep
  reset()
  local env = new_env(3, 100)
  local res = run(env)
  local out = env.goal._shield_scan
  check("split: plan set", res[#res] == "set", table.concat(res, ","))
  check("split: then the evaluate as with the knob off", some(function(c) return c.npb == 1 and not c.sfb end), #calls)
  check("split: no blocker search (sfb not run)", n_sfb == 0, n_sfb)
  local ref = (env.now - 1 == 102) and REF_OFF2 or one_go(3, env.now - 1)
  check("split: the take goes ahead, the knob-off answer", out and out.pt2 == true and deep_eq(out, ref), env.now)
  check("split: the fallback mark cleared with the run", env.goal._pt2_sfb_off == nil, env.goal._pt2_sfb_off)
  -- a safe point with no carried pill: no fallback, the blocker search runs
  no_safe = false
  reset()
  local out2 = one_go(3, 101)
  check("safe point: no second evaluate", all(function(c) return c.npb == 0 and c.sfb end), #calls)
  check("safe point: the blocker search ran once", n_sfb == 1, n_sfb)
  check("safe point: a v2 take", out2 and out2.pt2 == true, nil)
  reset()
  local env2 = new_env(3, 100)
  run(env2)
  check("split, safe point: no restart, sfb once", all(function(c) return c.npb == 0 and c.sfb end) and n_sfb == 1,
        n_sfb)
  V2.evaluate, V2.sfb = real_eval, real_sfb
  ARGS_NPB = 0
  GOAL_BLITZ = false
  C.PT2_STANDOFF_FIRST_BLOCKER = knob0
end

-- ── Blitz takes only: a solo take with the knobs on = the knobs off ─────
-- Andrew 2026-12-08: "I had actually meant ONLY for blitz, I did not
-- intend anything to touch the solo takes v2". A solo take (no _blitz), and
-- a blitz commander with no second tank yet (_blitz, no _pt2_blitz2), run
-- as with PT2_STANDOFF_FIRST_BLOCKER and PT2_TIE_TANK_ANGLE off: no
-- sfb_prep (every evaluate with the carried pill), no sfb, no no_safe
-- fallback, no PT2_SFB line, the same answer. A blitz of 2+ tanks still
-- runs sfb.
print("== blitz takes only: solo take with the knobs on = knobs off")
do
  local k_sfb, k_tie, p2 = C.PT2_STANDOFF_FIRST_BLOCKER, C.PT2_TIE_TANK_ANGLE, _G._PRINT2_ENABLED
  _G._PRINT2_ENABLED = true
  ARGS_NPB = 1
  local real_eval, real_sfb = V2.evaluate, V2.sfb
  local n_sfb, calls = 0, {}
  V2.sfb = function(inp, res) n_sfb = n_sfb + 1; return res, { tried = {}, why = "stub" } end
  -- no safe point while the carried pill is out: the no_safe fallback
  -- would run if sfb_prep ran
  V2.evaluate = function(inp, ...)
    local r = real_eval(inp, ...)
    calls[#calls + 1] = { npb = inp.num_pill_blockers, sfb = inp.sfb_npb ~= nil, carried = inp.carried_pills,
                          tie = inp.tie_tank_angle, blitz2 = inp.blitz2 }
    if inp.sfb_npb and r then r.best = nil end
    return r
  end
  local function reset() calls = {}; n_sfb = 0; for i = #lines, 1, -1 do lines[i] = nil end end
  local function all(f) for _, c in ipairs(calls) do if not f(c) then return false end end return #calls > 0 end
  local function knob_off_call(c) return c.npb == 1 and not c.sfb and c.carried == INFO.carried_pills and not c.tie end
  local function no_sfb_line() return find_line("PT2_SFB") == nil end
  INFO.carried_pills = 1
  for _, mode in ipairs({ false, "cmdr_alone" }) do
    local tag = mode and "blitz cmdr alone" or "solo"
    GOAL_BLITZ = mode
    C.PT2_STANDOFF_FIRST_BLOCKER, C.PT2_TIE_TANK_ANGLE = false, false
    reset()
    local ref1 = one_go(3, 101)
    local env0 = new_env(3, 100); run(env0)
    local ref2, ref2_now = env0.goal._shield_scan, env0.now
    C.PT2_STANDOFF_FIRST_BLOCKER, C.PT2_TIE_TANK_ANGLE = true, true
    reset()
    local out1, g1 = one_go(3, 101)
    check(tag .. ", one go: every evaluate as with the knobs off (carried pill in, no tie)",
          all(knob_off_call), #calls)
    check(tag .. ", one go: no sfb, no PT2_SFB, no fallback mark",
          n_sfb == 0 and no_sfb_line() and g1._pt2_sfb_off == nil, n_sfb)
    check(tag .. ", one go: the knob-off answer", out1 and out1.pt2 == true and deep_eq(out1, ref1), nil)
    reset()
    local env = new_env(3, 100); run(env)
    check(tag .. ", split: every evaluate as with the knobs off", all(knob_off_call), #calls)
    check(tag .. ", split: no sfb, no PT2_SFB, no restart", n_sfb == 0 and no_sfb_line() and env.now == ref2_now,
          env.now)
    check(tag .. ", split: the knob-off answer", deep_eq(env.goal._shield_scan, ref2), nil)
  end
  -- a blitz of 2+ tanks: sfb_prep runs, and the no_safe fallback with it
  GOAL_BLITZ = true
  reset()
  local out3, g3 = one_go(3, 101)
  check("blitz: first evaluate with no carried pill", calls[1] and calls[1].npb == 0 and calls[1].sfb
        and calls[1].blitz2 == true, nil)
  local last = calls[#calls]
  if HAS_PRINT2 then
    check("blitz: no safe point -> the no_safe fallback (PT2_SFB why=no_safe)",
          find_line("PT2_SFB .*why=no_safe") ~= nil and last and last.npb == 1 and not last.sfb, #calls)
  end
  -- with a safe point the blitz runs the blocker search
  V2.evaluate = function(inp, ...)
    local r = real_eval(inp, ...)
    calls[#calls + 1] = { npb = inp.num_pill_blockers, sfb = inp.sfb_npb ~= nil }
    return r
  end
  reset()
  one_go(3, 101)
  check("blitz, safe point: sfb ran once", n_sfb == 1 and calls[1] and calls[1].sfb, n_sfb)
  -- build_inp: the tie flag only on a blitz (the v2 evaluator's knob_inp:
  -- the old one has no tie flag)
  local ev0 = C.PT2_EVALUATOR
  C.PT2_EVALUATOR = "v2"
  local world, pill = make_world(0)
  local function tie_of(goal) return PA.build_inp({}, goal, INFO, world, pill, false, 1, 7.0, 100).tie_tank_angle end
  check("build_inp: tie on on a solo take", tie_of({}) == true and tie_of({ _blitz = true }) == true
        and tie_of({ _pt2_blitz2 = true }) == true, nil)
  check("build_inp: tie on on a 2+ tank blitz", tie_of({ _blitz = true, _pt2_blitz2 = true }) == true, nil)
  C.PT2_TIE_TANK_ANGLE = false
  check("build_inp: tie off with the knob off, blitz too", tie_of({ _blitz = true, _pt2_blitz2 = true }) == false, nil)
  -- a solo take on the v2 evaluator: PT2_TIE_TANK_ANGLE on = off (one go)
  V2.evaluate, V2.sfb = real_eval, real_sfb
  C.PT2_STANDOFF_FIRST_BLOCKER = false
  GOAL_BLITZ = false
  C.PT2_TIE_TANK_ANGLE = false
  local okr, ref_v2 = pcall(one_go, 3, 101)
  C.PT2_TIE_TANK_ANGLE = true
  local oko, out_v2 = pcall(one_go, 3, 101)
  check("v2 evaluator, solo, no tied points: PT2_TIE_TANK_ANGLE on = off", okr and oko and ref_v2 and ref_v2.pt2 == true
        and deep_eq(out_v2, ref_v2), okr and oko and "differ" or tostring(ref_v2))
  C.PT2_EVALUATOR = ev0
  INFO.carried_pills = nil
  V2.evaluate, V2.sfb = real_eval, real_sfb
  ARGS_NPB = 0
  GOAL_BLITZ = false
  C.PT2_STANDOFF_FIRST_BLOCKER, C.PT2_TIE_TANK_ANGLE, _G._PRINT2_ENABLED = k_sfb, k_tie, p2
end

-- ── PT2_SPLIT_FREEZE_FIX: a slow last finish froze the finish estimate ───
-- 20261212_020921 (Cyrus, bot2): one finish took 14.2 ms (fin_us=14205);
-- after it est_fin_ms stayed 14.206 and a tick had only ~10-11 ms free, so
-- the finish never ran: 323 age drops, 0 finishes, the take held the tank.
-- Here: the logged numbers (est_fin_ms = fin_last_ms = 14.206, 10.5 ms
-- free to the "split" deadline), time mode, PT2_SPLIT_DROP_NO_GIVEUP on.
print("== PT2_SPLIT_FREEZE_FIX (logged numbers: est 14.206 ms, 10.5 ms free)")
do
  local PD = require("pt2_dbl")
  C.PT2_EVALUATOR = "v2"
  C.PT2_SLICE_BY_TIME = true
  C.PT2_SPLIT_DROP_NO_GIVEUP = true
  local k_fix = C.PT2_SPLIT_FREEZE_FIX
  -- The four rings this group's numbers were made with. The 6.8 ring (Dec 21
  -- 2026) adds a fifth of scan work; the plain Lua planner this test runs then
  -- needs more than one age window for the scan alone, so runs drop before the
  -- finish. In game the C planner does the whole plan in one tick (3-4 ms).
  local k_rings = C.PT2_FARTHEST_RING_RADII
  C.PT2_FARTHEST_RING_RADII = { 7.4, 7.2, 7.0, 6.6 }
  local clk = rawget(_G, "clock_us") or function() return math.floor(os.clock() * 1e6) end
  local EST, FREE_MS = 14.206, 10.5
  local function tight(env)
    local t = PD._tstore(env.state)
    t.margin_ms, t.rest_hi = 0, {}
    env.state._think_t0_us = clk()
    env.state._v2_tgt_us = FREE_MS * 1000
    _G.brain = { targetMs = FREE_MS }
  end
  -- slow: each run's finish would be slow too (the estimate goes back to
  -- 14.206 after each reset)
  local function drive(on, slow, max)
    C.PT2_SPLIT_FREEZE_FIX = on
    local env = new_env(3, 100)
    local t = PD._tstore(env.state)
    t.est_fin_ms, t.fin_last_ms = EST, EST
    PA.last_run = nil
    local l0 = #lines
    local res, held = {}, 0
    for _ = 1, max do
      if slow and t.est_fin_ms == nil then t.est_fin_ms, t.fin_last_ms = EST, EST end
      tight(env)
      local r = tick(env)
      res[#res + 1] = r
      if r == "set" or r == "idle" then break end
      held = held + 1
    end
    local drops, fdrops = 0, 0
    for i = l0 + 1, #lines do
      if lines[i]:find("^PT2_SPLIT_DROP ") then drops = drops + 1 end
      if lines[i]:find("^PT2_SPLIT_FIN_DROP ") then fdrops = fdrops + 1 end
    end
    return { env = env, res = res, last = res[#res], held = held, drops = drops, fdrops = fdrops, t = t }
  end
  local age = (C.SHIELD_SCAN_CACHE_TICKS or 25) + 2
  local tries = C.SHIELD_SCAN_BLACKLIST_TRIES or 2

  -- knob off: the freeze (the old rules)
  local off = drive(false, false, 400)
  check("off: no plan in 400 brain ticks (take held)", off.last == "wait" and off.env.goal._shield_scan_pending, off.last)
  if HAS_PRINT2 then
    check("off: drops keep coming (>= 10)", off.drops >= 10, off.drops)
  end
  check("off: no finish ran", PA.last_run == nil, PA.last_run)
  check("off: est_fin_ms stays 14.206", math.abs((off.t.est_fin_ms or 0) - EST) < 1e-6, off.t.est_fin_ms)
  check("off: finish waits keep coming (>= 50)", (off.t.n_fin_wait or 0) >= 50, off.t.n_fin_wait)
  check("off: no FIN_DROP lines", off.fdrops == 0, off.fdrops)

  -- A. knob on: one drop, the estimate resets, the next run's finish runs
  local on = drive(true, false, 400)
  check("on: plan set", on.last == "set" and on.env.goal._shield_scan ~= nil, on.last)
  check("on: v2's plan (the finish ran, no give-up)", PA.last_run and PA.last_run.giveup == nil
        and on.env.goal._shield_scan.pt2 == true, PA.last_run and PA.last_run.giveup)
  if HAS_PRINT2 then
    check("on: one drop, while the finish waited", on.drops == 1 and on.fdrops == 1, on.drops .. "/" .. on.fdrops)
  end
  check("on: held at most 2 runs", on.held <= 2 * age, on.held)
  check("on: est_fin_ms is the new finish's", (on.t.est_fin_ms or EST) < EST and on.t.fin_last_ms ~= EST, on.t.est_fin_ms)
  check("on: counters cleared", on.env.goal._pt2_split_fin_drops == nil and on.env.goal._pt2_split_fin_reset == nil, nil)

  -- B. every finish too slow: off waits for good; on gives up after
  -- SHIELD_SCAN_BLACKLIST_TRIES drops to v1's plan (the take moves)
  local soff = drive(false, true, 400)
  check("slow, off: no plan in 400 brain ticks", soff.last == "wait", soff.last)
  local son = drive(true, true, 400)
  check("slow, on: plan set", son.last == "set", son.last)
  check("slow, on: GIVEUP why=fin_wait", PA.last_run and PA.last_run.giveup == "fin_wait", PA.last_run and PA.last_run.giveup)
  check("slow, on: v1's plan", son.env.goal._shield_scan == son.env.v1, son.env.goal._shield_scan)
  if HAS_PRINT2 then
    check("slow, on: TRIES finish drops", son.fdrops == tries and son.drops == tries, son.fdrops .. "/" .. son.drops)
  end
  check("slow, on: held at most TRIES + 1 runs", son.held <= (tries + 1) * age, son.held)
  if HAS_PRINT2 then
    check("slow, on: GIVEUP line", find_line("^PT2_SPLIT_GIVEUP .*why=fin_wait") ~= nil, nil)
  end
  check("slow, on: counters cleared", son.env.goal._pt2_split_fin_drops == nil and son.env.goal._pt2_split_drops == nil, nil)

  -- presets: KEEL and MAST keep the old rule
  check("KEEL off", C.PRESETS.keel.PT2_SPLIT_FREEZE_FIX == false, C.PRESETS.keel.PT2_SPLIT_FREEZE_FIX)
  check("MAST off", C.PRESETS.mast.PT2_SPLIT_FREEZE_FIX == false, C.PRESETS.mast.PT2_SPLIT_FREEZE_FIX)
  check("HELM (default) on", k_fix == true, k_fix)

  C.PT2_SPLIT_FREEZE_FIX = k_fix
  C.PT2_FARTHEST_RING_RADII = k_rings
  C.PT2_SPLIT_DROP_NO_GIVEUP = false
  C.PT2_SLICE_BY_TIME = false
  C.PT2_EVALUATOR = "old"
  _G.brain = { targetMs = 0 }
end

-- ── knob off: split_get finds nothing, after_scan unchanged ──────────────
print("== knob off")
do
  C.PT2_AFTER_SCAN_SPLIT = false
  local out, goal = one_go(3, 101)
  check("after_scan in one go still gives v2", out and out.pt2 == true, nil)
  check("no run on the goal", goal._pt2_split == nil, goal._pt2_split)
  C.PT2_AFTER_SCAN_SPLIT = true
end

C.PILLTAKE_V2_EVALUATOR = false
print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
