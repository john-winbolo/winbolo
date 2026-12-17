-- =========================================================================
-- test_gpb_team_cap.lua -- standalone unit tests (2026-12-05) for the
-- GET_PILL_BLOCKERS changes Andrew approved on 2026-12-05:
--   1. cap = floor(team_pills * GPB_TEAM_CAP_FRAC): 7 pills -> 1, 8 -> 2
--      (placed and carried pills both count).
--   2. in_use at the cap blocks the fetch (skip=team_cap); an ally's carried
--      pills on a take and an ally's fetch (capture_pill + pblk) count.
--   3. the fetch count is limited by cap - in_use.
--   4. range union: a pill only near the target is eligible (src=target).
--   5. the worst placed pill wins over a nearer pill.
--   6. solo blitz: only us on the blitz -> fetch; a 2-tank blitz -> skip;
--      a member who joins mid-fetch ends it ("blitz").
--   7. PP.counts: held / in-use blockers are not utility (cap on); the
--      spike team pill total is the same with the cap on and off.
--   8. knobs off = the old behaviour.
--   9. PRESETS.mast and PRESETS.keel: every GPB knob false.
-- No engine: influence is a stub, every tile is placeable.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_gpb_team_cap.lua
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
local spike  = require("spike")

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
cpf.influence_at   = function(x, y) return (x < 150) and -30 or 20 end
cpf.smart_cost_dij_only = function() return 10 end
U.is_placeable     = function() return true end
U.los_coverage     = function() return 0 end
U.ttype            = function() return 4 end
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

-- Position score stub: SCORE[pid] (lower = worse placed = picked first).
local SCORE = {}
local real_pos_terms = G.reposition_pos_terms
G.reposition_pos_terms = function(state, world, pid, p, ...)
  if SCORE[pid] then return SCORE[pid] end
  return real_pos_terms(state, world, pid, p, ...)
end

local NOW = 8000
local ME  = 0
local KNOBS = { "GET_PILL_BLOCKERS", "GPB_RANGE_TANK_OR_TARGET", "GPB_SOLO_BLITZ", "GPB_TEAM_CAP" }
local saved = {}
for _, k in ipairs(KNOBS) do saved[k] = C[k] end
local function knobs(on)
  for _, k in ipairs(KNOBS) do C[k] = on end
end

local function pill(mx, my, owner, hp, in_tank, owner_player)
  return { mx = mx, my = my, owner = owner, health = hp or 15,
           in_tank = in_tank or nil, owner_player = owner_player }
end
local function info_at(mx, my, carried)
  return { tankx = mx * 256 + 128, tanky = my * 256 + 128,
           carried_pills = carried or 0, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, shells = 40, trees = 40, mines = 0, player_number = ME }
end
-- The take target is pill 2 at (140,104); the tank is at (160,104).
-- Pill 1: our back pill 3 tiles east of the tank. extra = more far team
-- pills (back role, out of range of the tank and the target).
local function world_with(extra, more)
  local ps = {}
  ps[1] = pill(163, 104, "friendly", 5)
  ps[2] = pill(140, 104, "hostile", 15)
  for i = 1, extra or 0 do ps[100 + i] = pill(200 + i * 3, 200, "friendly", 15) end
  for id, p in pairs(more or {}) do ps[id] = p end
  return { pills = ps, bases = {} }
end
local function take_goal()
  return { kind = "attack_pill", target_id = 2, mx = 140, my = 104,
           _is_ppt = true, _shield_scan = {} }
end
local function new_state()
  return { tick = NOW, perc = { enemy_tanks = {} } }
end
local function clear_allies()
  for pn = 0, ally_state.MAX_TANKS - 1 do ally_state.clear(pn) end
end
-- Capture GET_PILL_BLOCKERS log lines.
local LOG = {}
_G.BRAIN_DEBUG_MODE = true
local p2mt = getmetatable(require("print2"))
local real_call = p2mt.__call
p2mt.__call = function(_, s)
  if type(s) == "string" and s:find("^GET_PILL_BLOCKERS") then LOG[#LOG + 1] = s end
end
local function last_log() return LOG[#LOG] or "" end

knobs(true)

-- ── 1. cap floor ─────────────────────────────────────────────────────────
print("1. cap floor")
do
  -- 7 team pills: pill 1 + 5 far placed + 1 carried by us.
  local w = world_with(5, { [50] = pill(160, 104, "friendly", 15, true, ME) })
  local st = new_state()
  local iu, tp, cap = A.gpb_team(st, w, info_at(160, 104, 1), NOW)
  check("7 team pills (placed + carried) -> cap 1", tp == 7 and cap == 1, tp .. "/" .. cap)
  check("not on a take: our carried pill is not in use", iu == 0, iu)
  w = world_with(6, { [50] = pill(160, 104, "friendly", 15, true, ME) })
  iu, tp, cap = A.gpb_team(st, w, info_at(160, 104, 1), NOW)
  check("8 team pills -> cap 2", tp == 8 and cap == 2, tp .. "/" .. cap)
  -- dead placed and hostile pills do not count
  w = world_with(6, { [60] = pill(220, 220, "friendly", 0), [61] = pill(10, 10, "hostile", 15) })
  iu, tp, cap = A.gpb_team(st, w, info_at(160, 104, 0), NOW)
  check("dead placed / hostile pills not counted", tp == 7 and cap == 1, tp)
end

-- ── 2. in_use at the cap blocks the fetch ────────────────────────────────
print("2. in_use at the cap")
do
  clear_allies()
  -- 4 team pills (cap 1) + ally p1 on a take carrying pill 70 -> in_use 1.
  local w = world_with(2, { [70] = pill(30, 30, "allied", 15, true, 1) })
  ally_state.set_info(1, NOW, { goal = "attack_pill", target = "99", carry = "70" })
  local st = new_state()
  local iu, tp, cap, held = A.gpb_team(st, w, info_at(160, 104, 0), NOW)
  check("ally carrying 1 on a take: in_use 1, cap 1", iu == 1 and tp == 4 and cap == 1,
        iu .. "/" .. tp .. "/" .. cap)
  check("ally's carried pill is held", held and held[70] == true)
  LOG = {}
  local goal = take_goal()
  local started = A.gpb_start(st, w, info_at(160, 104, 0), goal, NOW)
  check("in_use == cap: no fetch", started == false and goal.kind == "attack_pill")
  if HAS_PRINT2 then
    check("log: skip=team_cap in_use=1 team_pills=4 cap=1",
          last_log():find("skip=team_cap", 1, true) and last_log():find("in_use=1 team_pills=4 cap=1", 1, true),
          last_log())
  end
  -- the same ally not on a take: its pill is a reserve, not in use
  ally_state.set_info(1, NOW, { goal = "refuel", carry = "70" })
  iu = A.gpb_team(st, w, info_at(160, 104, 0), NOW)
  check("ally carrying off a take: in_use 0", iu == 0, iu)
  -- an ally fetch: capture_pill of a team pill whose tile is on its pblk
  local w2 = world_with(2, { [71] = pill(220, 150, "friendly", 15) })
  ally_state.set_info(1, NOW, { goal = "capture_pill", target = "71" })
  ally_state.set_handshake(1, NOW, "pblk", tostring(150 * 256 + 220))
  iu = A.gpb_team(st, w2, info_at(160, 104, 0), NOW)
  check("ally fetch (capture_pill + pblk tile): in_use 1", iu == 1, iu)
  ally_state.set_info(1, NOW, { goal = "capture_pill", target = "71" })
  ally_state.set_handshake(1, NOW, "pblk", "123")
  iu = A.gpb_team(st, w2, info_at(160, 104, 0), NOW)
  check("ally capture_pill without the tile on pblk: in_use 0", iu == 0, iu)
  clear_allies()
end

-- ── 3. fetch count limited by the cap ────────────────────────────────────
print("3. fetch count")
do
  clear_allies()
  -- 8 team pills (cap 2), ally on a take carrying 1 -> in_use 1, left 1.
  local w = world_with(5, { [70] = pill(30, 30, "allied", 15, true, 1),
                            [5] = pill(165, 106, "friendly", 5) })
  ally_state.set_info(1, NOW, { goal = "attack_pill", target = "99", carry = "70" })
  local st = new_state()
  local goal = take_goal()
  local started = A.gpb_start(st, w, info_at(160, 104, 0), goal, NOW)
  check("fetch starts (in_use 1 < cap 2)", started == true and st._gpb ~= nil)
  check("left = min(2 - 0, 2 - 1) = 1", st._gpb and st._gpb.left == 1, st._gpb and st._gpb.left)
  clear_allies()
  -- no ally: in_use 0, cap 2, we carry 1 -> left = min(1, 2) = 1
  st = new_state(); goal = take_goal()
  w = world_with(6, { [50] = pill(160, 104, "friendly", 15, true, ME) })
  st.goal = goal
  started = A.gpb_start(st, w, info_at(160, 104, 1), goal, NOW)
  check("we carry 1 on the take: in_use 1, left 1",
        started == true and st._gpb.left == 1 and st._gpb.tm.in_use == 1,
        st._gpb and (st._gpb.left .. " " .. st._gpb.tm.in_use))
  -- no ally, carry 0, 8 pills: left = 2
  st = new_state(); goal = take_goal()
  w = world_with(7)
  started = A.gpb_start(st, w, info_at(160, 104, 0), goal, NOW)
  check("in_use 0, cap 2: left 2", started == true and st._gpb.left == 2, st._gpb and st._gpb.left)
  -- our own fetch counts 1 (state._gpb) + the take's carried pills
  local iu = A.gpb_team(st, w, info_at(160, 104, 0), NOW)
  check("our fetch in progress: in_use 1", iu == 1, iu)
end

-- ── 4. range union ───────────────────────────────────────────────────────
print("4. range union")
do
  -- Tank far east (180,104): pill 1 (163,104) is 17 from the tank, out.
  -- Pill 3 at (149,104): 9 from the target (140,104), 31 from the tank.
  -- (Within PILL_FIRE_RANGE 8 of the live hostile target a pill is
  -- covered and never eligible, so the target band is 8 < d <= 10.)
  cpf.influence_at = function(x, y) return (x < 145) and -30 or 20 end
  local w = world_with(6, { [3] = pill(149, 104, "friendly", 5) })
  w.pills[1] = nil
  local st = new_state()
  local f, why = A.gpb_pick(st, w, info_at(180, 104, 0), 2, NOW)
  check("pill only near the target is eligible (src=target)",
        f and f.pid == 3 and f.src == "target", f and (f.pid .. " " .. f.src) or why)
  C.GPB_RANGE_TANK_OR_TARGET = false
  f, why = A.gpb_pick(st, w, info_at(180, 104, 0), 2, NOW)
  check("knob off: tank only -> none_in_range", f == nil and why == "none_in_range", why)
  C.GPB_RANGE_TANK_OR_TARGET = true
  -- a pill near both (tank at 160: 10 from the tank, 10 from the target)
  w.pills[4] = pill(150, 104, "friendly", 5)
  SCORE[4] = -1000
  f = A.gpb_pick(st, w, info_at(160, 104, 0), 2, NOW)
  check("pill near both: src=both", f and f.pid == 4 and f.src == "both", f and f.src)
  SCORE[4] = nil
  cpf.influence_at = function(x, y) return (x < 150) and -30 or 20 end
end

-- ── 5. worst placed wins over a nearer pill ──────────────────────────────
print("5. worst placed wins")
do
  -- pill 1 at 3 tiles (score 50); pill 6 at 9 tiles (score 10): 6 wins.
  local w = world_with(6, { [6] = pill(169, 104, "friendly", 5) })
  SCORE[1], SCORE[6] = 50, 10
  local f = A.gpb_pick(new_state(), w, info_at(160, 104, 0), 2, NOW)
  check("lower score wins though farther", f and f.pid == 6, f and f.pid)
  SCORE[1], SCORE[6] = 10, 10
  f = A.gpb_pick(new_state(), w, info_at(160, 104, 0), 2, NOW)
  check("tie: the nearer pill (tank distance)", f and f.pid == 1, f and f.pid)
  SCORE[1], SCORE[6] = nil, nil
end

-- ── 6. solo blitz ────────────────────────────────────────────────────────
print("6. solo blitz")
do
  clear_allies()
  local w = world_with(7)
  local st = new_state()
  local goal = take_goal(); goal._blitz = true
  st.goal = goal
  LOG = {}
  local started = A.gpb_start(st, w, info_at(160, 104, 0), goal, NOW)
  check("blitz with only us: fetch starts", started == true and st._gpb ~= nil)
  if HAS_PRINT2 then
    check("log: blitz_n=1", last_log():find("blitz_n=1", 1, true), last_log())
  end
  -- mid-fetch: the commander's squad target is the take; no member yet
  st.squad_blitz_target = 2
  local info = info_at(160, 104, 0)
  A.gpb_tick(st, w, info, NOW + 30)
  check("no member: the fetch goes on", st._gpb ~= nil)
  -- a member joins (attack_pill on the target, past negotiation)
  ally_state.set_info(1, NOW + 40, { goal = "attack_pill", target = "2", role = "s", cmdr = "0", sqst = "go" })
  A.gpb_tick(st, w, info, NOW + 60)
  check("member joined: fetch ends (blitz)", st._gpb == nil and goal.kind == "attack_pill"
        and goal._gpb_resume == true, goal.kind)
  if HAS_PRINT2 then
    check("log: result=blitz blitz_n=2", last_log():find("result=blitz", 1, true)
          and last_log():find("blitz_n=2", 1, true), last_log())
  end
  -- a 2-tank blitz at start: skip
  st = new_state(); goal = take_goal(); goal._blitz = true
  started = A.gpb_start(st, w, info_at(160, 104, 0), goal, NOW + 100)
  if HAS_PRINT2 then
    check("2-tank blitz: skip=blitz", started == false and last_log():find("skip=blitz", 1, true), last_log())
  end
  -- a negotiating ally does not count
  ally_state.set_info(1, NOW, { goal = "attack_pill", target = "2", role = "s", cmdr = "0", sqst = "nego" })
  st = new_state(); goal = take_goal(); goal._blitz = true
  started = A.gpb_start(st, w, info_at(160, 104, 0), goal, NOW)
  check("ally still negotiating: counts as solo", started == true)
  -- a committed soldier is never solo
  clear_allies()
  st = new_state(); st.squad_blitz_accepted = 3
  goal = take_goal(); goal._blitz = true
  started = A.gpb_start(st, w, info_at(160, 104, 0), goal, NOW)
  check("committed soldier: skip=blitz", started == false)
  -- knob off: any blitz skips
  C.GPB_SOLO_BLITZ = false
  st = new_state(); goal = take_goal(); goal._blitz = true
  started = A.gpb_start(st, w, info_at(160, 104, 0), goal, NOW)
  check("GPB_SOLO_BLITZ off: solo blitz skips", started == false)
  C.GPB_SOLO_BLITZ = true
  clear_allies()
end

-- ── 7. portfolio counts ──────────────────────────────────────────────────
print("7. portfolio counts")
do
  -- 2 placed back pills (one _in_use), 1 carried held, 1 carried not held.
  local ps = {
    [1] = pill(200, 60, "friendly", 15),
    [2] = pill(205, 60, "friendly", 15),
    [3] = pill(0, 0, "friendly", 15, true, ME),
    [4] = pill(0, 0, "allied", 15, true, 1),
  }
  ps[2]._in_use = true
  ps[3]._blk_held = true
  local w = { pills = ps }
  local info = info_at(160, 104, 1)
  C.GPB_TEAM_CAP = true
  local c = PP.counts(w, NOW, true)
  check("cap on: utility = 1 (the not-held carried pill)", c.utility == 1, c.utility)
  check("cap on: back = 1 (in-use pill left out)", c.back == 1, c.back)
  local t_on = spike.team_pills(w, info, c)
  C.GPB_TEAM_CAP = false
  c = PP.counts(w, NOW, true)
  check("cap off: utility = 3 (old: in-use + carried)", c.utility == 3, c.utility)
  local t_off = spike.team_pills(w, info, c)
  check("spike team pills the same (4) on and off", t_on == 4 and t_off == 4, t_on .. "/" .. t_off)
  C.GPB_TEAM_CAP = true
end

-- ── 8. knobs off = old behaviour ─────────────────────────────────────────
print("8. knobs off")
do
  clear_allies()
  C.GPB_RANGE_TANK_OR_TARGET, C.GPB_SOLO_BLITZ, C.GPB_TEAM_CAP = false, false, false
  -- 2 team pills: cap would be 0, but no cap -> fetch, left 2
  local w = world_with(1)
  local st = new_state(); local goal = take_goal()
  LOG = {}
  local started = A.gpb_start(st, w, info_at(160, 104, 0), goal, NOW)
  check("no cap: fetch with 2 team pills, left 2", started == true and st._gpb.left == 2,
        st._gpb and st._gpb.left)
  check("log has no cap fields", not last_log():find("in_use=", 1, true), last_log())
  st = new_state(); goal = take_goal(); goal._blitz = true
  started = A.gpb_start(st, w, info_at(160, 104, 0), goal, NOW)
  check("solo blitz skips", started == false)
  C.GET_PILL_BLOCKERS = false
  check("GET_PILL_BLOCKERS off by knob", C.GET_PILL_BLOCKERS == false)
  knobs(true)
end

-- ── 9. presets ───────────────────────────────────────────────────────────
print("9. presets")
for _, k in ipairs(KNOBS) do
  -- GET_PILL_BLOCKERS: off in HELM again since 2026-12-10 (Andrew).
  local want = (k ~= "GET_PILL_BLOCKERS")
  check("HELM default " .. k .. " = " .. tostring(want), saved[k] == want, saved[k])
  check("PRESETS.mast." .. k .. " = false", C.PRESETS.mast[k] == false, C.PRESETS.mast[k])
  check("PRESETS.keel." .. k .. " = false", C.PRESETS.keel[k] == false, C.PRESETS.keel[k])
end
check("GPB_TEAM_CAP_FRAC = 0.25", C.GPB_TEAM_CAP_FRAC == 0.25, C.GPB_TEAM_CAP_FRAC)

for k, v in pairs(saved) do C[k] = v end
p2mt.__call = real_call
print(string.format("%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
