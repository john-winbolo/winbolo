-- =========================================================================
-- test_pt2_dbl.lua -- standalone unit tests (2026-11-18) for pt2_dbl.lua,
-- the PT2_DOUBLE_TAKE_DISCOUNT cache pool 6 reads, and the row text.
--
--   * knob off: no run, no state written.
--   * the partner filter, one run per tick, the think-time limit.
--   * the cache: kept while true, dropped on health / owner / carried /
--     trees / age / a wall square near a chain pill.
--   * the row condition (safe, kills >= 2, carried pills and trees for
--     the plan; have/need not checked).
--   * the run cost before the first run (first tick, seed, last think).
--   * the exclusions: summed contrib, the other pills' coverage disks.
--   * the row text: chip and every excluded amount.
--   * a killed part: counted next think, job and v2 cache dropped, the
--     kill cost held until a real take measures v2 (PT2_DBL_KILL_SAMPLE).
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_pt2_dbl.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end
-- PT2_DBL_NO_CROSS_INFLUENCE reads the influence map: 0 here (no front)
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end

local C = require("constants")
-- the old (work budget) rules; the time rules have their own section
C.PT2_SLICE_BY_TIME = false
-- the pump before the queue; PT2_DBL_PUMP_AT_END has its own section
C.PT2_DBL_PUMP_AT_END = false
-- these tests stub pilltake_v2_old: run the old evaluator (pt2_eval)
C.PT2_EVALUATOR = "old"
-- the step 5 knobs have their own section; the sections before it run
-- the old rules
C.PT2_SLICE_MARGIN_FROM_MISS = false
C.PT2_SPLIT_HEALTH_REFRESH = false
C.PT2_SPLIT_DROP_NO_GIVEUP = false
C.PT2_SPLIT_FIRST = false

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

-- ── Stubs: v2 answers what the test sets ──────────────────────────────────
local runs = 0
local answer = nil        -- res.best the stub returns
package.loaded["pt2_attack"] = {
  build_inp = function(state, goal, info, world, pill)
    local ids, pills = {}, {}
    for id, p in pairs(world.pills) do ids[p] = id; pills[#pills + 1] = p end
    return { ids = ids, A = pill, pills = pills }
  end,
}
-- split jobs: each group_step is one part of part_us on the fake clock
local T = 1000000
_G.clock_us = function() return T end
local part_us, n_parts_job = 900, 3
package.loaded["pilltake_v2_old"] = {
  evaluate_group = function(inp)
    runs = runs + 1
    return { best = answer }
  end,
  group_begin = function(inp) return { inp = inp, list = {}, i = 0, res = nil } end,
  group_step = function(job)
    runs = runs + 1
    T = T + part_us
    job.i = job.i + 1
    if job.i >= n_parts_job then job.res = { best = answer, A = job.inp.A }; return true end
    return false
  end,
  group_parts_left = function(job) return n_parts_job - job.i end,
}
_G.brain = nil

local D = require("pt2_dbl")

local function pill(mx, my, hp, owner) return { mx = mx, my = my, health = hp or 15, owner = owner or "hostile" } end
local A, B = pill(100, 100), pill(106, 100)
local FAR = pill(160, 160)
local world = { pills = { [1] = A, [2] = B, [3] = FAR } }
local info = { carried_pills = 1, trees = 10, man_status = 0 }
local function chain_answer()
  return { safe = true, chain_mode = true, kills = 2, have = 10, need = 10,
           chain = { A, B }, plan = { { kind = "pill" }, { kind = "wall" }, { kind = "wall" } } }
end

local saved = {}
for _, k in ipairs({ "PT2_DOUBLE_TAKE_DISCOUNT", "PILLTAKE_V2_EVALUATOR", "PT2_CHAINS", "PT2_DBL_SPLIT", "PT2_DBL_PART_LEAVE_REST", "PT2_DBL_PART_SLICE_TICKS" }) do saved[k] = C[k] end
C.PT2_DBL_SPLIT = false   -- the one-go path first; the split has its own section

-- ── knob off ──────────────────────────────────────────────────────────────
print("knob off")
C.PT2_DOUBLE_TAKE_DISCOUNT = false
local state = { tick = 0 }
answer = chain_answer()
check("off: no answer", D.get(state, world, info, 1, A, 10) == nil)
check("off: no run", runs == 0, runs)
check("off: no state", state._pt2_dbl == nil)
C.PT2_DOUBLE_TAKE_DISCOUNT = true
C.PT2_CHAINS = false
check("chains off: no answer", D.get(state, world, info, 1, A, 10) == nil)
C.PT2_CHAINS = true
C.PILLTAKE_V2_EVALUATOR = true

-- ── partner filter and run limit ─────────────────────────────────────────
print("filter and limit")
check("FAR has no partner", D.has_partner(world, FAR) == false)
check("A has partner B", D.has_partner(world, A) == true)
check("FAR: no answer", D.get(state, world, info, 3, FAR, 10) == nil)
check("FAR: no run", runs == 0, runs)
local e = D.get(state, world, info, 1, A, 10)
check("A: run once", runs == 1 and e ~= nil, runs)
check("A: chain ids 1-2", e and table.concat(e.ids, "-") == "1-2", e and table.concat(e.ids, "-"))
check("A: walls 2, trees need 4", e and e.walls == 2 and e.trees_need == 4)
check("A: plan drops 1 pill", e and e.pills == 1)
check("B same tick: limit 1 per tick", D.get(state, world, info, 2, B, 10) == nil and runs == 1, runs)
check("A same tick: cached", D.get(state, world, info, 1, A, 10) == e and runs == 1, runs)
check("B next tick: runs", D.get(state, world, info, 2, B, 11) ~= nil and runs == 2, runs)
-- think-time limit
state._pt2_dbl.by_id[2] = nil
state._pt2_dbl.est_ms = 2
_G.brain = { lastThinkMs = 9, targetMs = 10 }
check("no time left: no run", D.get(state, world, info, 2, B, 12) == nil and runs == 2, runs)
_G.brain = { lastThinkMs = 7, targetMs = 10 }
check("time left: runs", D.get(state, world, info, 2, B, 13) ~= nil and runs == 3, runs)
_G.brain = nil

-- ── run cost before the first run ────────────────────────────────────────
print("first run cost")
do
  local st = { tick = 0 }
  local n0 = runs
  _G.brain = { lastThinkMs = 0, targetMs = 10 }
  check("first tick (no last think): no run", D.get(st, world, info, 1, A, 1) == nil and runs == n0, runs)
  _G.brain = { lastThinkMs = 6, targetMs = 10 }
  check("unseeded: estimate = last think", D._est_ms(st._pt2_dbl, st, 6) == 6)
  check("unseeded, last 6 of 10: no run", D.get(st, world, info, 1, A, 2) == nil and runs == n0, runs)
  st._pt2_v2_last_us = 3000
  check("seeded from the take's v2 run", D._est_ms(st._pt2_dbl, st, 6) == 3)
  check("seed 3 + last 6 < 10: runs", D.get(st, world, info, 1, A, 3) ~= nil and runs == n0 + 1, runs)
  local s = st._pt2_dbl
  check("first run sets the estimate to its own cost", s.n_runs == 1 and s.est_ms == s.run_us_sum / 1000, s.est_ms)
  check("after a run: own estimate, not the seed", D._est_ms(s, st, 6) == s.est_ms)
  _G.brain = { lastThinkMs = 0, targetMs = 0 }
  check("no target published: no limit", D._est_ms(s, st, 0) == s.est_ms)
  _G.brain = nil
end

-- ── cache drops ──────────────────────────────────────────────────────────
print("cache")
local function fresh(t)
  state._pt2_dbl.by_id = {}
  local r = D.get(state, world, info, 1, A, t)
  return r
end
local n
fresh(100); n = runs
check("kept at age 250", D.get(state, world, info, 1, A, 350) ~= nil and runs == n, runs)
check("dropped at age 251", D.get(state, world, info, 1, A, 351) ~= nil and runs == n + 1, runs)
fresh(400); n = runs
B.health = 14
check("B health change: run again", D.get(state, world, info, 1, A, 401) ~= nil and runs == n + 1, runs)
fresh(500); n = runs
B.owner = "neutral"
check("B owner change: run again", D.get(state, world, info, 1, A, 501) ~= nil and runs == n + 1, runs)
B.owner = "hostile"
fresh(600); n = runs
-- PT2_V2_CACHE on: a carried trees change keeps the result (v2 reads no
-- carried trees); off: it runs again, as before
local o_pc = C.PT2_V2_CACHE
C.PT2_V2_CACHE = true
info.trees = 9
check("trees change, cache on: kept", D.get(state, world, info, 1, A, 601) ~= nil and runs == n, runs)
C.PT2_V2_CACHE = false
info.trees = 10
check("trees change, cache off: run again", D.get(state, world, info, 1, A, 602) ~= nil and runs == n + 1, runs)
C.PT2_V2_CACHE = o_pc
fresh(700); n = runs
info.carried_pills = 0
check("carried change: run again", D.get(state, world, info, 1, A, 701) ~= nil and runs == n + 1, runs)
info.carried_pills, info.trees = 1, 10
fresh(800); n = runs
D.on_tile(state, 106 + 9, 100, C.T_GRASS)
check("grass near B: kept", state._pt2_dbl.by_id[1] ~= nil)
D.on_tile(state, 106 + 10, 100, C.T_BUILDING)
check("wall 10 from B: kept", state._pt2_dbl.by_id[1] ~= nil)
D.on_tile(state, 106 + 9, 100, C.T_BUILDING)
check("wall 9 from B: dropped", state._pt2_dbl.by_id[1] == nil)

-- ── PT2_DBL_SPLIT: a run as a job of parts spread over ticks ───────────
print("split")
do
  C.PT2_DBL_SPLIT = true
  local st = { tick = 10 }
  local function at(t) st.tick = t; return t end
  local n0 = runs
  part_us, n_parts_job = 900, 5
  -- spread 5 (the knob, no tier row), 5 parts: one part per tick
  check("start: no answer yet", D.get(st, world, info, 1, A, at(10)) == nil)
  local s = st._pt2_dbl
  check("start: part 0 ran, 5 parts known", runs == n0 + 1 and s.job and s.job.n == 1 and s.job.total == 5,
        s.job and s.job.total)
  check("open job: no second job", D.get(st, world, info, 2, B, at(10)) == nil and s.n_jobs == 1)
  D.pump(st, world, info, at(10))
  check("tick 0: part 1 not due yet", s.job.n == 1, s.job.n)
  for t = 11, 13 do D.pump(st, world, info, at(t)) end
  check("ticks 1-3: one part each", s.job and s.job.n == 4, s.job and s.job.n)
  D.pump(st, world, info, at(14))
  check("tick 4: done after 5 parts", s.job == nil and s.by_id[1] ~= nil and runs == n0 + 5, runs - n0)
  check("done: 5 ticks", s.job_ticks[5] == 1)
  check("done: cached answer", D.get(st, world, info, 1, A, at(15)) == s.by_id[1])
  -- 3 parts over 5 ticks: due on ticks 0, 1, 3
  s.by_id[2] = nil
  n_parts_job = 3
  D.get(st, world, info, 2, B, at(20))
  check("due k=1 at tick 1", D._part_due(s.job, 21) and not D._part_due(s.job, 20))
  D.pump(st, world, info, at(21))
  check("due k=2 at tick 3", s.job.n == 2 and not D._part_due(s.job, 22) and D._part_due(s.job, 23))
  -- a tick with no pump: the due part catches up
  D.pump(st, world, info, at(24))
  check("catch-up: done at tick 4", s.job == nil and s.by_id[2] ~= nil)
  -- the tier row: spread 25, 5 parts: one part every 5 ticks
  st._capacity = { dbl_spread = 25, dbl_split = 50 }
  s.by_id[1] = nil
  n_parts_job = 5
  D.get(st, world, info, 1, A, at(30))
  for t = 31, 34 do D.pump(st, world, info, at(t)) end
  check("spread 25: no part on ticks 1-4", s.job and s.job.n == 1, s.job and s.job.n)
  D.pump(st, world, info, at(35))
  check("spread 25: part 1 on tick 5", s.job and s.job.n == 2, s.job and s.job.n)
  D.pump(st, world, info, at(45))
  check("spread 25: missed ticks 10 caught up", s.job and s.job.n == 4, s.job and s.job.n)
  D.pump(st, world, info, at(50))
  check("spread 25: done on tick 20", s.job == nil and s.by_id[1] ~= nil)
  st._capacity = nil
  -- the safety net: this think so far plus one part must stay under the target
  s.by_id[1] = nil
  _G.brain = { lastThinkMs = 5, targetMs = 10 }
  st._think_t0_us = T - 9500            -- 9.5 ms so far + 0.9 >= 10
  check("no room: no start", D.get(st, world, info, 1, A, at(60)) == nil and s.job == nil)
  st._think_t0_us = T - 8000            -- 8.0 + 0.9 < 10
  D.get(st, world, info, 1, A, at(61))
  check("room: start", s.job and s.job.n == 1)
  st._think_t0_us = T - 9500
  local w0 = s.n_wait
  D.pump(st, world, info, at(62))
  check("due part waits for room", s.job.n == 1 and s.n_wait == w0 + 1, s.n_wait)
  st._think_t0_us = T
  D.pump(st, world, info, at(63))
  check("next tick: the late part and the due one run", s.job.n == 3, s.job.n)
  -- PT2_DBL_PART_LEAVE_REST: the rest-of-think EWMA also needs room
  s.job = nil; s.by_id[1] = nil
  st._think_t0_us = T - 8000            -- 8.0 + 0.9 < 10, + rest 1.5 >= 10
  s.rest_ms = 1.5
  C.PT2_DBL_PART_LEAVE_REST = true
  check("rest: no start", D.get(st, world, info, 1, A, at(64)) == nil and s.job == nil)
  C.PT2_DBL_PART_LEAVE_REST = false
  D.get(st, world, info, 1, A, at(65))
  check("rest knob off: start", s.job and s.job.n == 1)
  C.PT2_DBL_PART_LEAVE_REST = true
  -- the sample: time since the pump mark, this tick's parts taken off
  s.rest_ms = 2
  s.rest_mark_tick, s.rest_mark_us, s.rest_part_us = 66, T - 5000, 1000
  D.note_think_end(st, 66)
  local a = C.CAPACITY_EWMA_ALPHA or 0.2
  check("rest sample: EWMA of 4 ms", math.abs(s.rest_ms - (2 * (1 - a) + 4 * a)) < 1e-9, s.rest_ms)
  D.note_think_end(st, 66)
  check("rest sample: once per mark", math.abs(s.rest_ms - (2 * (1 - a) + 4 * a)) < 1e-9, s.rest_ms)
  s.rest_ms = nil
  _G.brain = nil
  st._think_t0_us = nil
  s.job = nil
  -- drop: a snapshot pill changes
  s.by_id[1] = nil
  local d0 = s.n_drop
  D.get(st, world, info, 1, A, at(70))
  B.health = 13
  D.pump(st, world, info, at(71))
  check("pill change: dropped", s.job == nil and s.n_drop == d0 + 1 and s.by_id[1] == nil)
  B.health = 15
  -- drop: a wall near the target
  D.get(st, world, info, 1, A, at(80))
  D.on_tile(st, 100 + 3, 100, C.T_BUILDING)
  D.pump(st, world, info, at(80))
  check("wall near the job: dropped", s.job == nil and s.n_drop == d0 + 2)
  -- the cap: a job not done in dbl_split ticks is dropped
  st._capacity = { dbl_spread = 25, dbl_split = 3 }
  D.get(st, world, info, 1, A, at(90))
  D.pump(st, world, info, at(92))
  check("cap: still open at tick 2", s.job ~= nil)
  D.pump(st, world, info, at(93))
  check("cap: dropped at the cap", s.job == nil and s.n_drop_cap == 1, s.n_drop_cap)
  st._capacity = nil
  part_us, n_parts_job = 900, 3
  C.PT2_DBL_SPLIT = false
end

-- ── PT2_DBL_PART_SLICE_TICKS: a part over several ticks ────────────────
print("slice")
do
  C.PT2_DBL_SPLIT = true
  local OLD = package.loaded["pilltake_v2_old"]
  local step0 = OLD.group_step
  -- the fake part: 3 slices (the slicer yields twice), then its old step
  local made = 0
  OLD.slicer = function(inp, n, yield)
    made = made + 1
    return { fn = function() yield() end, ticks = n }
  end
  OLD.group_step = function(job)
    local fn = job.inp.v2_slice
    if fn then fn(); fn() end
    return step0(job)
  end
  local st = { tick = 100 }
  local function at(t) st.tick = t; return t end
  part_us, n_parts_job = 900, 2
  -- off (0): the part runs in one call, as before
  C.PT2_DBL_PART_SLICE_TICKS = 0
  D.get(st, world, info, 1, A, at(100))
  local s = st._pt2_dbl
  check("off: no slicer", made == 0 and s.job and s.job.co == nil and s.job.n == 1)
  D.pump(st, world, info, at(102))
  check("off: done on tick 2 (part 2 of 2 due at floor(1 * 5 / 2))", s.job == nil and s.by_id[1] ~= nil)
  -- on (3): each part goes on over 3 calls, one call per tick
  C.PT2_DBL_PART_SLICE_TICKS = 3
  s.by_id[1] = nil
  local n0 = runs
  check("on: no answer at start", D.get(st, world, info, 1, A, at(110)) == nil)
  check("on: part 1 yielded", made == 1 and s.job and s.job.co ~= nil and s.job.n == 0 and runs == n0,
        s.job and s.job.n)
  D.pump(st, world, info, at(110))
  check("on: no second slice on the same tick", s.job.slices == 1, s.job.slices)
  D.pump(st, world, info, at(111))
  check("on: slice 2", s.job.n == 0 and s.job.slices == 2, s.job.slices)
  D.pump(st, world, info, at(112))
  check("on: part 1 done, part 2 yielded", s.job.n == 1 and s.job.total == 2 and s.job.co ~= nil
        and made == 2 and runs == n0 + 1, s.job.n)
  D.pump(st, world, info, at(113))
  D.pump(st, world, info, at(114))
  check("on: done after 6 slices", s.job == nil and s.by_id[1] ~= nil and runs == n0 + 2)
  check("on: inputs left clean", s.by_id[1] ~= nil)
  -- a pill change drops a job with a part half done
  s.by_id[1] = nil
  D.get(st, world, info, 1, A, at(120))
  A.health = 14
  D.pump(st, world, info, at(121))
  check("on: dropped half done", s.job == nil and s.by_id[1] == nil)
  A.health = 15
  C.PT2_DBL_PART_SLICE_TICKS = 0
  OLD.group_step, OLD.slicer = step0, nil
  part_us, n_parts_job = 900, 3
  C.PT2_DBL_SPLIT = false
end

-- ── a killed part (PT2_DBL_KILL_SAMPLE) ─────────────────────────────────
print("kill")
do
  C.PT2_DBL_SPLIT = true
  local o_ks = C.PT2_DBL_KILL_SAMPLE
  local OLD = package.loaded["pilltake_v2_old"]
  local step0 = OLD.group_step
  local aborted = 0
  OLD.group_abort = function() aborted = aborted + 1 end
  local st = { tick = 200 }
  local function at(t) st.tick = t; return t end
  part_us, n_parts_job = 900, 3
  _G.brain = { lastThinkMs = 5, targetMs = 10 }
  st._think_t0_us = T
  st._pt2_v2_last_us = 900
  -- the kill: the part's think never returns (the error rises past pump)
  OLD.group_step = function() error("x.lua:1: tick_budget_exceeded", 0) end
  local ok = pcall(D.get, st, world, info, 1, A, at(200))
  local s = st._pt2_dbl
  check("killed: error rises", not ok)
  check("killed: part left open", s.part_open ~= nil)
  OLD.group_step = step0
  C.PT2_DBL_KILL_SAMPLE = true
  _G.brain = { lastThinkMs = 10, targetMs = 10, wasKilled = true }
  st._think_t0_us = T
  D.pump(st, world, info, at(201))
  check("next think: kill counted, job and v2 cache dropped",
        s.n_kill == 1 and s.job == nil and s.part_open == nil and aborted == 1 and s.kills_by_id[1] == 1)
  check("estimate = target x CAPACITY_KILLED_COST_MULT",
        math.abs(D._est_part_ms(s, st) - 10 * C.CAPACITY_KILLED_COST_MULT) < 1e-9, D._est_part_ms(s, st))
  _G.brain = { lastThinkMs = 5, targetMs = 10 }
  check("kill cost holds: no new job", D.get(st, world, info, 1, A, at(202)) == nil and s.job == nil)
  st._pt2_v2_last_us = 800   -- a real take measured v2 again
  check("new take measure ends the hold", math.abs(D._est_part_ms(s, st) - 0.8) < 1e-9, D._est_part_ms(s, st))
  D.get(st, world, info, 1, A, at(203))
  check("then a job starts", s.job ~= nil and s.job.n == 1)
  -- knob off: the job still goes, the estimate stays
  s.job = nil; s.by_id[1] = nil
  OLD.group_step = function() error("x.lua:1: tick_budget_exceeded", 0) end
  pcall(D.get, st, world, info, 1, A, at(210))
  OLD.group_step = step0
  C.PT2_DBL_KILL_SAMPLE = false
  local est0 = D._est_part_ms(s, st)
  D.pump(st, world, info, at(211))
  check("knob off: job dropped, estimate kept",
        s.n_kill == 2 and s.job == nil and aborted == 2 and D._est_part_ms(s, st) == est0, D._est_part_ms(s, st))
  -- an error that is not a kill clears the open part at once
  OLD.group_step = function() error("boom", 0) end
  D.get(st, world, info, 1, A, at(220))
  OLD.group_step = step0
  check("other error: no open part", s.part_open == nil and s.n_kill == 2)
  OLD.group_abort = nil
  C.PT2_DBL_KILL_SAMPLE = o_ks
  C.PT2_DBL_SPLIT = false
  _G.brain = nil
  st._think_t0_us = nil
end

-- ── PT2_SLICE_BY_TIME: parts run to a deadline ──────────────────────────
print("time")
do
  C.PT2_DBL_SPLIT = true
  C.PT2_SLICE_BY_TIME = true
  local o_lr = C.PT2_DBL_PART_LEAVE_REST
  C.PT2_DBL_PART_LEAVE_REST = false
  local OLD = package.loaded["pilltake_v2_old"]
  local step0 = OLD.group_step
  -- the fake part: two stop points, each 600 us of work; the slicer stops
  -- at a point at or past the deadline (no progress rule in this stub)
  local made, by_time_arg = 0, nil
  OLD.slicer = function(inp, n, yield, bt)
    made, by_time_arg = made + 1, bt
    return { fn = function() T = T + 600; if T >= (inp.v2_deadline_us or math.huge) then yield() end end, ticks = n }
  end
  OLD.group_step = function(job)
    local fn = job.inp.v2_slice
    if fn then fn(); fn() end
    return step0(job)
  end
  local st = { tick = 300 }
  local function at(t) st.tick = t; return t end
  local function think(t, tgt, killed, last)
    -- last: brain.lastThinkMs (nil: no hidden-time sample)
    _G.brain = { targetMs = tgt, lastThinkMs = last, wasKilled = killed or false }
    st._think_t0_us = T
    D.time_think_start(st)
    return at(t)
  end
  part_us, n_parts_job = 900, 2
  -- the deadline: think start + target - (rest_hi + margin)
  think(300, 10)
  local t = st._v2_time
  check("margin starts at PT2_SLICE_MARGIN_MS", t.margin_ms == C.PT2_SLICE_MARGIN_MS, t.margin_ms)
  check("deadline = t0 + tgt - margin", D.v2_deadline(st, "dbl") == st._think_t0_us + 10000 - C.PT2_SLICE_MARGIN_MS * 1000,
        D.v2_deadline(st, "dbl"))
  -- deadline past at the part's start: no job starts
  T = st._think_t0_us + 10000 - C.PT2_SLICE_MARGIN_MS * 1000 - 999
  check("< PT2_SLICE_MIN_FREE_MS free: no start", D.get(st, world, info, 1, A, 300) == nil and st._pt2_dbl.job == nil)
  -- a new think with time: the job starts, the slicer is by time
  -- 1 ms free: the part starts, and its second stop point is past the
  -- deadline (it yields there)
  think(301, 10)
  T = D.v2_deadline(st, "dbl") - 1000
  D.get(st, world, info, 1, A, 301)
  local s = st._pt2_dbl
  check("time on: every part sliced, by time", made == 1 and by_time_arg == true and s.job and s.job.co ~= nil)
  check("part 0 cost logged", s.job.us0 ~= nil)
  -- the next think starts 50 us before its deadline: the part waits, state kept
  local co0, sl0 = s.job.co, s.job.slices
  think(302, 10)
  T = D.v2_deadline(st, "dbl") - 50
  D.pump(st, world, info, 302)
  check("deadline past at the start: part waits with its state", s.job and s.job.co == co0 and s.job.slices == sl0)
  -- a think with time: it goes on, to the end of the job
  for k = 303, 340 do
    if not s.job then break end
    think(k, 10)
    D.pump(st, world, info, k)
  end
  check("job done by time", s.job == nil and s.by_id[1] ~= nil)
  -- no dbl_split cap drop in time mode: a job older than the cap goes on
  s.by_id[1] = nil
  think(400, 10)
  D.get(st, world, info, 1, A, 400)
  local job = s.job
  think(400 + (C.PT2_DBL_SPLIT_MAX_TICKS or 10) + 3, 10)
  T = D.v2_deadline(st, "dbl") - 50      -- no time: the job only waits
  D.pump(st, world, info, st.tick)
  check("no cap drop by time", s.job == job and s.n_drop_cap == 0, s.n_drop_cap)
  -- the rest sample: exit - mark - v2 us after the mark; rest_hi decays
  think(500, 10)
  D.time_mark(st, "dbl", 500)
  D.v2_add_us(st, 2000)
  T = T + 5000
  D.time_think_end(st, 500)
  check("rest sample = 3 ms", math.abs((t.rest_hi.dbl or 0) - 3) < 1e-9, t.rest_hi.dbl)
  think(501, 10)
  D.time_mark(st, "dbl", 501)
  T = T + 1000
  D.time_think_end(st, 501)
  check("rest_hi = max(sample, rest_hi x (1 - decay))",
        math.abs(t.rest_hi.dbl - 3 * (1 - C.PT2_REST_HI_DECAY)) < 1e-9, t.rest_hi.dbl)
  check("deadline takes rest_hi off", math.abs(D.v2_deadline(st, "dbl")
        - (st._think_t0_us + 10000 - (t.rest_hi.dbl + t.margin_ms) * 1000)) < 1e-6)
  check("a site with no mark this think: no sample", (t.rest_hi.split or 0) == 0)
  -- the hidden part of a think: lastThinkMs less the part seen (t0 to exit)
  check("no lastThinkMs: no hidden sample", (t.rest_hi.hid or 0) == 0, t.rest_hi.hid)
  think(510, 10, false, 1 + 2.5)          -- the last think saw 1 ms (T + 1000)
  check("hidden = lastThinkMs - seen (2.5 ms)", math.abs((t.rest_hi.hid or 0) - 2.5) < 1e-9, t.rest_hi.hid)
  check("deadline takes the hidden part off too", math.abs(D.v2_deadline(st, "dbl")
        - (st._think_t0_us + 10000 - (t.rest_hi.dbl + 2.5 + t.margin_ms) * 1000)) < 1e-6)
  T = T + 1000
  D.time_think_end(st, 510)
  think(511, 10, true, 20)                -- a killed think: no hidden sample
  check("killed think: no hidden sample", math.abs(t.rest_hi.hid - 2.5) < 1e-9, t.rest_hi.hid)
  think(512, 10, false, 30)               -- no exit seen since: no sample
  check("no exit seen: no hidden sample", math.abs(t.rest_hi.hid - 2.5) < 1e-9, t.rest_hi.hid)
  t.rest_hi.hid = nil
  -- a kill: margin + max(0.5, over), capped; no decay after a killed think
  local m0 = t.margin_ms
  think(600, 10, true, 10.2)
  check("killed think: no decay", t.margin_ms == m0, t.margin_ms)
  D.time_kill(st)
  check("kill: margin + 0.5 (over 0.2 < 0.5)", math.abs(t.margin_ms - (m0 + 0.5)) < 1e-9, t.margin_ms)
  think(601, 10, true, 13)
  D.time_kill(st)
  check("kill: margin + over (3 ms)", math.abs(t.margin_ms - (m0 + 3.5)) < 1e-9, t.margin_ms)
  think(602, 10, true, 20)
  D.time_kill(st)
  check("margin capped at PT2_SLICE_MARGIN_MAX_MS", t.margin_ms == C.PT2_SLICE_MARGIN_MAX_MS, t.margin_ms)
  think(603, 10)
  check("decay after a think with no kill", math.abs(t.margin_ms - (C.PT2_SLICE_MARGIN_MAX_MS - C.PT2_SLICE_MARGIN_DECAY_MS)) < 1e-9, t.margin_ms)
  t.margin_ms = C.PT2_SLICE_MARGIN_MS
  think(604, 10)
  check("margin floor PT2_SLICE_MARGIN_MS", t.margin_ms == C.PT2_SLICE_MARGIN_MS, t.margin_ms)
  -- a killed part in time mode: the step 1 discard and a bigger margin
  s.job = nil; s.by_id[1] = nil
  think(700, 10)
  OLD.group_step = function() error("x.lua:1: tick_budget_exceeded", 0) end
  pcall(D.get, st, world, info, 1, A, 700)
  OLD.group_step = step0
  local nk = s.n_kill
  think(701, 10, true, 12)
  D.pump(st, world, info, 701)
  check("killed part: discarded, margin + 2", s.n_kill == nk + 1 and s.job == nil
        and math.abs(t.margin_ms - (C.PT2_SLICE_MARGIN_MS + 2)) < 1e-9, t.margin_ms)
  -- ── PT2_DBL_PUMP_AT_END: the pump at the think's end ──
  C.PT2_DBL_PUMP_AT_END = true
  t.margin_ms = C.PT2_SLICE_MARGIN_MS
  t.rest_hi.dbl, t.rest_hi.split, t.rest_hi.hid = 4, 0, 1.5
  t.sampled.dbl = true
  think(800, 10)
  check("at end: pump_at_end on", D.pump_at_end() == true)
  check("at end: \"end\" deadline = t0 + tgt - hid - margin (no dbl rest)",
        math.abs(D.v2_deadline(st, "end") - (st._think_t0_us + 10000 - (1.5 + t.margin_ms) * 1000)) < 1e-6,
        D.v2_deadline(st, "end"))
  check("at end: the dbl deadline still takes the dbl rest",
        math.abs(D.v2_deadline(st, "dbl") - (st._think_t0_us + 10000 - (4 + 1.5 + t.margin_ms) * 1000)) < 1e-6)
  -- get opens the job (part 0) but runs no part: the pump at the end does
  s.job = nil; s.by_id[2] = nil
  local made0 = made
  D.get(st, world, info, 2, A, 800)
  check("at end: get opens the job, no part yet", s.job and s.job.n == 0 and s.job.co == nil and made == made0)
  -- mark_site: the dbl mark at the old place, no part runs there
  D.mark_site(st, 800)
  check("at end: mark_site marks dbl", t.mark_tick.dbl == 800 and s.job.co == nil)
  -- the pump at the end: room up to the "end" deadline, not the dbl one
  T = D.v2_deadline(st, "dbl") + 500      -- past the dbl deadline
  D.pump_end(st, world, info, 800)
  check("at end: the part runs past the dbl deadline", s.job == nil or s.job.co ~= nil or s.job.n >= 1, s.job and s.job.n)
  check("at end: site cleared after the pump", s.site == nil)
  check("at end: the end pump makes no dbl mark", t.mark_tick.dbl == 800)
  -- a kill inside the end pump goes on up (the think is killed)
  s.job = nil; s.by_id[3] = nil
  think(810, 10)
  D.get(st, world, info, 3, A, 810)
  OLD.group_step = function() error("x.lua:1: tick_budget_exceeded", 0) end
  local okk, ek = pcall(D.pump_end, st, world, info, 810)
  OLD.group_step = step0
  check("at end: a kill in the end pump is raised", okk == false and tostring(ek):find("tick_budget_exceeded", 1, true) ~= nil)
  check("at end: site cleared after a kill", s.site == nil)
  check("at end: the killed part is open for settle_kill", s.part_open ~= nil)
  -- PT2_REST_WARN: no warning on a first sample of 0, a flag on > 0
  t.rest_hi.split, t.sampled.split, t.pos.split, t.warned.split = nil, nil, nil, nil
  think(820, 10)
  D.time_mark(st, "split", 820)
  D.time_think_end(st, 820)
  check("rest warn: a first sample of 0 is not flagged", not t.warned.split and not t.pos.split)
  think(821, 10)
  D.time_mark(st, "split", 821)
  T = T + 700
  D.time_think_end(st, 821)
  check("rest warn: a sample > 0 is noted", t.pos.split == true and not t.warned.split)
  C.PT2_DBL_PUMP_AT_END = false
  s.job, s.part_open = nil, nil
  -- no target published: no deadline
  _G.brain = { targetMs = 0 }
  D.time_think_start(st)
  check("no target: no deadline", D.v2_deadline(st, "dbl") == math.huge)
  OLD.group_step, OLD.slicer = step0, nil
  part_us, n_parts_job = 900, 3
  C.PT2_SLICE_BY_TIME = false
  C.PT2_DBL_PART_LEAVE_REST = o_lr
  C.PT2_DBL_SPLIT = false
  _G.brain = nil
  st._think_t0_us = nil
end

-- ── step 5 (Nov 30): PT2_SLICE_MARGIN_FROM_MISS, PT2_SPLIT_FIRST ─────────
print("step 5")
do
  C.PT2_DBL_SPLIT = true
  C.PT2_SLICE_BY_TIME = true
  local o_lr = C.PT2_DBL_PART_LEAVE_REST
  C.PT2_DBL_PART_LEAVE_REST = false
  local OLD = package.loaded["pilltake_v2_old"]
  local step0 = OLD.group_step
  OLD.slicer = function(inp, n, yield, bt)
    return { fn = function() T = T + 600; if T >= (inp.v2_deadline_us or math.huge) then yield() end end, ticks = n }
  end
  OLD.group_step = function(job)
    local fn = job.inp.v2_slice
    if fn then fn(); fn() end
    return step0(job)
  end
  local st = { tick = 900 }
  local function think(t, tgt, killed, last)
    _G.brain = { targetMs = tgt, lastThinkMs = last, wasKilled = killed or false }
    st._think_t0_us = T
    D.time_think_start(st)
    st.tick = t
    return t
  end
  local function near(a, b) return math.abs(a - b) < 1e-9 end
  -- the margin from measured misses
  C.PT2_SLICE_MARGIN_FROM_MISS = true
  local lo, pad = C.PT2_SLICE_MARGIN_MS, C.PT2_SLICE_MISS_PAD_MS
  local o_win, o_rank = C.PT2_SLICE_MISS_WIN, C.PT2_SLICE_MISS_RANK
  C.PT2_SLICE_MISS_WIN, C.PT2_SLICE_MISS_RANK = 4, 2
  think(900, 10)
  local t = st._v2_time
  check("miss: margin starts at PT2_SLICE_MARGIN_MS", t.margin_ms == lo, t.margin_ms)
  D.time_dl_used(st, "split")              -- v2 ran to the split deadline
  think(901, 10, false, 11)                -- planned end 10 - 1.5: over 2.5
  check("miss: one sample, rank 2 not reached: margin stays", t.ov_hi == 0 and t.margin_ms == lo
        and t.ov_n.split == 1, t.margin_ms)
  D.time_dl_used(st, "dbl")
  think(902, 10, false, 10)                -- over 1.5
  check("miss: rank 2 of (2.5, 1.5) = 1.5", near(t.ov_hi, 1.5) and near(t.margin_ms, 1.5 + pad), t.ov_hi)
  local m2 = t.margin_ms
  think(903, 10, false, 30)                -- no deadline used: no sample
  check("miss: no deadline used, no sample, no change", near(t.ov_hi, 1.5) and t.margin_ms == m2, t.margin_ms)
  D.time_dl_used(st, "dbl")
  think(904, 10, false, 5)                 -- an early end: a low sample
  check("miss: an early end does not lower rank 2 yet", near(t.ov_hi, 1.5) and t.ov_n.dbl == 2, t.ov_hi)
  D.time_dl_used(st, "dbl")
  think(905, 10, false, 5)
  D.time_dl_used(st, "dbl")
  think(906, 10, false, 5)                 -- window now holds 1.5 and three low samples
  check("miss: old stall leaves the window", t.ov_hi == 0 and t.margin_ms == lo, t.ov_hi)
  -- one stall alone does not raise the margin; a second one does
  D.time_dl_used(st, "dbl")
  think(907, 10, false, 20)
  check("miss: one stall alone: margin stays", t.margin_ms == lo, t.margin_ms)
  -- a kill inside v2 work: measured like a miss; the kill adds nothing
  D.v2_open(st, true)
  think(908, 10, true, 12)                 -- over = 12 - (10 - lo) = 3.5; rank 2 = 3.5
  local want = 12 - (10 - lo) + pad
  check("miss: kill in v2 work measured", t.ov_n.kill == 1 and near(t.margin_ms, want), t.margin_ms)
  D.time_kill(st)
  check("miss: time_kill adds nothing", near(t.margin_ms, want), t.margin_ms)
  D.v2_open(st, true)
  think(909, 10, true, 40)
  check("miss: capped at PT2_SLICE_MARGIN_MAX_MS", t.margin_ms == C.PT2_SLICE_MARGIN_MAX_MS, t.margin_ms)
  -- a kill outside v2 work (no deadline used): no sample
  local hi0 = t.ov_hi
  think(910, 10, true, 40)
  check("miss: kill outside v2 work, no sample", t.ov_hi == hi0, t.ov_hi)
  C.PT2_SLICE_MISS_WIN, C.PT2_SLICE_MISS_RANK = o_win, o_rank
  t.ov_win, t.ov_wpos, t.ov_hi, t.margin_ms = {}, 0, 0, lo
  check("miss: log fields", D.time_fields(st, {}):find("ov_hi=", 1, true) ~= nil)
  C.PT2_SLICE_MARGIN_FROM_MISS = false
  check("miss off: no log fields", D.time_fields(st, {}):find("ov_hi=", 1, true) == nil)
  -- PT2_SPLIT_FIRST: no new shadow part on a tick with an open split run
  t.margin_ms = lo
  C.PT2_SPLIT_FIRST = true
  local s
  think(950, 1000)
  st._pt2_split_open = 950
  D.get(st, world, info, 1, A, 950)
  s = st._pt2_dbl
  check("split first: get opens the job, no part", s.job and s.job.n == 0 and s.job.co == nil
        and s.n_split_first == 1, s.n_split_first)
  think(951, 1000)
  st._pt2_split_open = 951
  D.pump(st, world, info, 951)
  check("split first: the pump starts no part", s.job and s.job.n == 0 and s.n_split_first == 2, s.n_split_first)
  think(952, 1000)
  D.pump(st, world, info, 952)
  check("split first: no open run, the part runs", s.job == nil or s.job.n > 0 or s.job.co ~= nil)
  -- the pump at the think's end runs after the split: it may start a part
  s.job = nil; s.by_id[1] = nil
  think(953, 1000)
  st._pt2_split_open = 953
  D.get(st, world, info, 1, A, 953)
  local nsf = s.n_split_first
  check("split first: a new job waits for the split", s.job and s.job.n == 0, s.job and s.job.n)
  think(954, 1000)
  st._pt2_split_open = 954
  D.pump_end(st, world, info, 954)
  check("split first: the end pump runs a part after the split",
        (s.job == nil or s.job.n > 0 or s.job.co ~= nil) and s.n_split_first == nsf, s.n_split_first)
  C.PT2_SPLIT_FIRST = false
  -- PT2_SLICE_REAL_DEADLINE: the host's deadline less post_hi and the margin
  local o_real = C.PT2_SLICE_REAL_DEADLINE
  C.PT2_SLICE_REAL_DEADLINE = true
  local tt = st._v2_time
  tt.post_hi = nil
  _G.brain = { targetMs = 10, lastThinkMs = 5, wasKilled = false, deadline_us = T + 9000,
               last_ret_us = T - 1000, last_post_us = 300 }
  st._think_t0_us = T
  D.time_think_start(st)
  check("real dl: post_hi from last_post_us", near(tt.post_hi, 0.3), tt.post_hi)
  check("real dl: end site", near(D.v2_deadline(st, "end"), T + 9000 - (0.3 + tt.margin_ms) * 1000),
        D.v2_deadline(st, "end"))
  check("real dl: split site keeps the rest", D.v2_deadline(st, "split") <= D.v2_deadline(st, "end"))
  check("real dl: the deadline is kept for the kill log", tt.dl_last == T + 9000, tt.dl_last)
  _G.brain.last_post_us = 100
  D.time_think_start(st)
  check("real dl: post_hi is a high mark", tt.post_hi > 0.1 and tt.post_hi <= 0.3, tt.post_hi)
  -- the kill log waits for the think's print2.set_tick in debug builds
  local o_dbg, o_print = rawget(_G, "BRAIN_DEBUG_MODE"), print
  local o_se, o_ef = C.PT2_DBL_STDERR_LOG, C.PT2_DBL_EVENT_FILE
  local got = {}
  C.PT2_DBL_STDERR_LOG, C.PT2_DBL_EVENT_FILE = true, nil
  _G.print = function(l) if type(l) == "string" and l:find("^PT2_KILL_GAP") then got[#got + 1] = l end end
  _G.BRAIN_DEBUG_MODE = true
  _G.brain.wasKilled, _G.brain.last_ret_us, _G.brain.lastThinkMs = true, T + 9500, 10
  st._think_t0_us = T
  D.time_think_start(st)
  local kept = st._pt2_kill_gap_line
  D.emit_kill_gap(st)
  local n_debug = #got
  _G.BRAIN_DEBUG_MODE = false
  D.time_think_start(st)
  _G.print, _G.BRAIN_DEBUG_MODE = o_print, o_dbg
  C.PT2_DBL_STDERR_LOG, C.PT2_DBL_EVENT_FILE = o_se, o_ef
  _G.brain.wasKilled = false
  if HAS_PRINT2 then
    check("kill gap: debug build keeps the line for after set_tick", kept ~= nil and kept:find("^PT2_KILL_GAP") ~= nil, kept)
    check("kill gap: emit writes it once and clears it", n_debug == 1 and st._pt2_kill_gap_line == nil, n_debug)
    check("kill gap: release build writes it at once", #got == 2, #got)
  end
  -- PT2_GAP_SAMPLE_EVERY: one think in N logs the last think's gap parts
  local o_every = C.PT2_GAP_SAMPLE_EVERY
  C.PT2_GAP_SAMPLE_EVERY = 2
  _G.BRAIN_DEBUG_MODE = true
  local b = _G.brain
  b.gap_valid, b.gap_pre_us, b.gap_info_us, b.gap_map_us, b.gap_push_us = 1, 100, 1200, 30, 400
  b.gap_wall_us, b.gap_cpu_us, b.gap_call_us, b.gap_coast = 1730, 1500, T - 50, 3
  b.last_ret_us = T + 100
  tt.n_gap = 0
  st._think_t0_us = T
  D.time_think_start(st)
  local l1 = st._pt2_gap_sample_line
  st._think_t0_us = T
  D.time_think_start(st)
  local l2 = st._pt2_gap_sample_line
  _G.BRAIN_DEBUG_MODE = o_dbg
  if HAS_PRINT2 then
    check("gap sample: one think in N", l1 == nil and l2 ~= nil and l2:find("^PT2_GAP_SAMPLE") ~= nil, l2)
    check("gap sample: the parts", l2 and l2:find("info_ms=1.200", 1, true) and l2:find("cpu_ms=1.500", 1, true)
          and l2:find("luapre_ms=0.050", 1, true) and l2:find("coast=3", 1, true), l2)
  end
  st._pt2_gap_sample_line = nil
  C.PT2_GAP_SAMPLE_EVERY = 0
  tt.n_gap = 0
  D.time_think_start(st)
  D.time_think_start(st)
  check("gap sample: 0 = off", st._pt2_gap_sample_line == nil)
  C.PT2_GAP_SAMPLE_EVERY = o_every
  -- PT2_REST_TAIL: the end site keeps room for the Lua after the end pump
  local o_tail = C.PT2_REST_TAIL
  C.PT2_REST_TAIL = true
  tt.rest_hi.tail = nil
  s.job = nil
  D.pump_end(st, world, info, 960)
  check("tail: the end pump marks its exit", tt.tail_mark_us == T and tt.tail_mark_tick == 960, tt.tail_mark_us)
  T = T + 700
  D.time_tail_end(st, 960)
  check("tail: a sample at the think's return", near(tt.rest_hi.tail, 0.7) and tt.tail_mark_us == nil, tt.rest_hi.tail)
  check("tail: end site", near(D.v2_deadline(st, "end"), b.deadline_us - (tt.post_hi + 0.7 + tt.margin_ms) * 1000),
        D.v2_deadline(st, "end"))
  D.time_tail_end(st, 960)
  check("tail: no mark, no sample", near(tt.rest_hi.tail, 0.7), tt.rest_hi.tail)
  D.pump_end(st, world, info, 961)
  T = T + 300
  D.time_tail_end(st, 962)
  check("tail: a mark of another tick gives no sample", near(tt.rest_hi.tail, 0.7), tt.rest_hi.tail)
  D.pump_end(st, world, info, 963)
  T = T + 300
  D.time_tail_end(st, 963)
  check("tail: a high mark", tt.rest_hi.tail < 0.7 and tt.rest_hi.tail > 0.3, tt.rest_hi.tail)
  D.pump_end(st, world, info, 964)
  b.wasKilled, b.last_ret_us = true, tt.tail_mark_us + 2500
  st._think_t0_us = T
  D.time_think_start(st)
  b.wasKilled = false
  check("tail: a kill after the end pump gives a sample", near(tt.rest_hi.tail, 2.5) and tt.tail_mark_us == nil, tt.rest_hi.tail)
  C.PT2_REST_TAIL = false
  check("tail off: end site as before", near(D.v2_deadline(st, "end"), b.deadline_us - (tt.post_hi + tt.margin_ms) * 1000),
        D.v2_deadline(st, "end"))
  D.pump_end(st, world, info, 965)
  check("tail off: no mark", tt.tail_mark_us == nil, tt.tail_mark_us)
  C.PT2_REST_TAIL = o_tail
  C.PT2_SLICE_REAL_DEADLINE = false
  check("real dl off: target rule", near(D.v2_deadline(st, "end"),
        T + 10000 - ((tt.rest_hi.hid or 0) + tt.margin_ms) * 1000), D.v2_deadline(st, "end"))
  _G.brain.deadline_us = nil
  C.PT2_SLICE_REAL_DEADLINE = true
  check("real dl: no host deadline, target rule", near(D.v2_deadline(st, "end"),
        T + 10000 - ((tt.rest_hi.hid or 0) + tt.margin_ms) * 1000), D.v2_deadline(st, "end"))
  C.PT2_SLICE_REAL_DEADLINE = o_real
  s.job = nil; s.by_id[1] = nil
  OLD.group_step, OLD.slicer = step0, nil
  C.PT2_SLICE_BY_TIME = false
  C.PT2_DBL_PART_LEAVE_REST = o_lr
  C.PT2_DBL_SPLIT = false
  _G.brain = nil
end

-- ── row condition ────────────────────────────────────────────────────────
print("condition")
local base = { safe = true, kills = 2, ids = { 1, 2 }, have = 10, need = 10, trees = 4, trees_need = 4,
               pills = 1, carried = 1 }
local function with(k, v) local t = {}; for a, b in pairs(base) do t[a] = b end; t[k] = v; return t end
check("qualifies", D.qualifies(base) == true)
check("unsafe", select(2, D.qualifies(with("safe", false))) == "unsafe")
check("one kill", select(2, D.qualifies(with("kills", 1))) == "kills")
check("have 0 < need 10, plan drops our pill: qualifies", D.qualifies(with("have", 0)) == true)
check("plan drops more pills than carried", select(2, D.qualifies(with("pills", 2))) == "pills")
check("trees short", select(2, D.qualifies(with("trees", 3))) == "trees")
check("nil", select(2, D.qualifies(nil)) == "none")

-- ── exclusions ───────────────────────────────────────────────────────────
print("exclusions")
local ka, kb = 100 * 256 + 100, 100 * 256 + 106
local threat = { pill_contrib = {
  [ka] = { [5] = 10, [6] = 4 },
  [kb] = { [6] = 3, [7] = 2 },
} }
local ent = { pos = { { 100, 100 }, { 106, 100 } }, ids = { 1, 2 } }
local ex, other = D.exclusions(ent, threat)
check("contrib sums A and B", ex.contrib[5] == 10 and ex.contrib[6] == 7 and ex.contrib[7] == 2)
check("other is B only", other[5] == nil and other[6] == 3 and other[7] == 2)
local ncov, on_b, off = 0, ex.cov_excl[kb], ex.cov_excl[100 * 256 + 116]
for _ in pairs(ex.cov_excl) do ncov = ncov + 1 end
check("cov disk R=9 has 253 squares", ncov == 253, ncov)
check("cov on B = 1", on_b == 1, on_b)
check("cov 10 squares off = nil", off == nil, off)
check("cov target not excluded", ex.cov_excl[ka] == 1, ex.cov_excl[ka])  -- A is 6 from B: in B's disk
local ex2 = D.exclusions(ent, threat)
check("same tables: cached", ex2.contrib == ex.contrib)
threat.pill_contrib[kb] = { [6] = 1 }
local ex3 = D.exclusions(ent, threat)
check("threat rebuild: new sum", ex3.contrib ~= ex.contrib and ex3.contrib[6] == 5)
local sx = D.other_set({ ids = { 1, 2, 5 } })
check("other set", sx[2] and sx[5] and not sx[1])

-- ── row text ─────────────────────────────────────────────────────────────
print("row text")
local PR = require("pool_render")
local row = { _p = 6, cost = 100, raw = 12, _mx = 100, _my = 100, _id = 1, _spot = 40, _spot_mx = 95, _spot_my = 100,
  _travel = 12, _travel_wound = 1, _stale = 0, _diff = 30, _anger = 0, _xfire = 0, _intcpt = 0,
  _hp = 1, _wound = 1, _hpv = 15, _ammo = 0, _sh_now = 40, _ttc = 0, _pa = 0, _age = 0, _fin_mult = 1, _fin_wphp = 0, _fin_age = 0, _fin_wpid = -1, _commit_mult = 1, _sh_end = 25,
  _dbl = { mult = 0.6, ids = { 1, 2 }, kills = 2, have = 10, need = 10, pills = 1, walls = 2, age = 7,
           diff1 = 130, xfire_ex = 25, spot_ex = 18, travel_ex = 0 } }
local f = PR.get_formula(row) or ""
-- the chip value stays under 32 chars (pool_grid.cpp drops a longer one
-- from its term table); the plan details moved to the dbl: line
check("chip", f:find("x dbl{0.60 chain 1-2}", 1, true) ~= nil, f)
check("plan details in dbl: line", f:find("safe chain 1-2 that kills 2 once its plan stands (1 carried pill(s) dropped, 2 wall(s)", 1, true) ~= nil
  and f:find("cached 7 ticks", 1, true) ~= nil and f:find("have=10 need=10", 1, true) ~= nil, f)
check("spot -chain", f:find("spot{40 -chain 18}", 1, true) ~= nil, f)
check("diff single", f:find("diff{30 single=130}", 1, true) ~= nil, f)
check("xfire -chain", f:find("xfire{0 -chain 25}", 1, true) ~= nil, f)
check("pickup -chain", f:find("pickup{12 -chain 0}", 1, true) ~= nil, f)
row._dbl.skip = "blitz"; row.formula = nil
f = PR.get_formula(row) or ""
check("blitz skip chip", f:find("x dbl{skip: blitz 1-2}", 1, true) ~= nil, f)
row._dbl = nil; row.formula = nil
f = PR.get_formula(row) or ""
check("no dbl: no chip", f:find("dbl{", 1, true) == nil and f:find("-chain", 1, true) == nil, f)

for k, v in pairs(saved) do C[k] = v end
print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
