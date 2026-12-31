-- =========================================================================
-- test_defend_uncovered_no_hyst.lua -- standalone unit tests (2026-12-06)
-- for two bug fixes from debug session 20261205_233341_2_shakedown_oil bot0
-- t=37550. bot0 drove to capture base #14 at (137,109). Our pill #15 at
-- (129,122) was shot by enemy tank #2 and its defend alarm came on. The pool:
--   defend_pill@129,122 total=389.4 base=34.5 sw=30.0 cmt=325.0
--   capture_base@137,109 total=62.6
-- capture_base won and the pill died at t=37615. No ally answered the alarm.
-- cmt 325 = GOAL_COMMITMENT_CAP 75 + CAPTURE_BASE_COMMITMENT_BONUS 250, and
-- bot0 never shot base #14.
--
--   C.DEFEND_ALARM_UNCOVERED_NO_HYST: an alarmed defend_pill row that no ally
--     answers pays no switch and no commitment. An ally on defend_pill or
--     repair_pill for that pill (or placing round it): normal hysteresis.
--   C.CAPTURE_BASE_COMMIT_AFTER_SHOT: CAPTURE_BASE_COMMITMENT_BONUS only when
--     this bot shot that base down itself.
-- Both: on by default, off in PRESETS.keel and PRESETS.mast.
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_defend_uncovered_no_hyst.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
local function cap(...)
  local t = {}
  for i = 1, select("#", ...) do t[#t + 1] = tostring((select(i, ...))) end
  LOG[#LOG + 1] = table.concat(t, "")
end
package.loaded["print2"] = cap
_G.print2 = cap
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.cpf_dijkstra_lookup_by_kind = function() return 100 end
_G.cpf_influence_at = function() return 0 end
_G.cpf_dijkstra_next_step = _G.cpf_dijkstra_next_step or function() return nil end
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.get_terrain = function() return 7 end
_G.cpf_dijkstra_trace_path = function() return nil end

local C  = require("constants")
C.DEFEND_ALARM_V2 = false   -- 2026-12-06: this file tests the old alarm (knob on: test_defend_alarm_v2.lua)
local G  = require("goals")
local AS = require("ally_state")
G.warm_ready = function() return true end   -- section 3: run goal_selection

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

local NOW = 37550
local PID, PMX, PMY = 15, 129, 122
local BMX, BMY = 137, 109

local function world()
  return { pills = { [PID] = { mx = PMX, my = PMY, owner = "friendly", health = 6 } },
           bases = {}, tanks = {} }
end
-- 2v2: allies 0x5 (p0, p2) of 4 players, R = 1.
local function info(pn)
  return { player_number = pn or 0, allies = 0x5, num_players = 4, objects = {},
           tankx = 135 * 256, tanky = 116 * 256, man_x = 135 * 256, man_y = 116 * 256,
           man_status = C.LGM_INTANK, trees = 5, gun_angle = 0, angle = 0, speed = 0,
           shells = 20, mines = 0, armour = 40 }
end
local function alarm_goal()
  return { kind = "defend_pill", mx = PMX, my = PMY, target_id = PID, alarm = true,
           pill_mx = PMX, pill_my = PMY }
end
local function cap_goal()
  return { kind = "capture_base", mx = BMX, my = BMY, target_id = 14 }
end
-- foes: enemy tank #2 near the pill (and a second one when asked, so one
-- ally responder does not make the pill well defended).
local function state(goal, two_foes)
  local et = { { id = 2, mx = 131, my = 127, dist = 7 } }
  if two_foes then et[2] = { id = 3, mx = 127, my = 127, dist = 8 } end
  return { tick = NOW, goal = goal or cap_goal(), goal_set_tick = NOW - 356,
           perc = { enemy_tanks = et } }
end
local function ally(pn, fields)
  AS.init()
  if pn then AS.set_info(pn, NOW, fields) end
end

-- ── 0. knobs ─────────────────────────────────────────────────────────────
print("0. knobs")
check("DEFEND_ALARM_UNCOVERED_NO_HYST default true", C.DEFEND_ALARM_UNCOVERED_NO_HYST == true)
check("keel DEFEND_ALARM_UNCOVERED_NO_HYST = false", C.PRESETS.keel.DEFEND_ALARM_UNCOVERED_NO_HYST == false)
check("mast DEFEND_ALARM_UNCOVERED_NO_HYST = false", C.PRESETS.mast.DEFEND_ALARM_UNCOVERED_NO_HYST == false)
check("CAPTURE_BASE_COMMIT_AFTER_SHOT default true", C.CAPTURE_BASE_COMMIT_AFTER_SHOT == true)
check("keel CAPTURE_BASE_COMMIT_AFTER_SHOT = false", C.PRESETS.keel.CAPTURE_BASE_COMMIT_AFTER_SHOT == false)
check("mast CAPTURE_BASE_COMMIT_AFTER_SHOT = false", C.PRESETS.mast.CAPTURE_BASE_COMMIT_AFTER_SHOT == false)
do
  local PR = require("pool_render")
  local seen = {}
  for _, n in ipairs(PR.C_NAMES) do seen[n] = true end
  check("C_NAMES has DEFEND_ALARM_UNCOVERED_NO_HYST", seen.DEFEND_ALARM_UNCOVERED_NO_HYST)
  check("C_NAMES has CAPTURE_BASE_COMMIT_AFTER_SHOT", seen.CAPTURE_BASE_COMMIT_AFTER_SHOT)
end

-- ── 1. responders / uncovered row ────────────────────────────────────────
print("1. defend_uncovered_row")
do
  local w = world()
  ally(nil)
  check("no ally: 0 responders", G.defend_alarm_responders(state(), w, info(), w.pills[PID]) == 0)
  check("no ally: uncovered", G.defend_uncovered_row(state(), w, info(), alarm_goal()) == true)

  ally(2, { goal = "defend_pill", target = tostring(PID) })
  check("ally p2 defend_pill target=15: 1 responder",
        G.defend_alarm_responders(state(nil, true), w, info(), w.pills[PID]) == 1)
  check("ally p2 defend_pill target=15: covered",
        G.defend_uncovered_row(state(nil, true), w, info(), alarm_goal()) == false)

  ally(2, { goal = "repair_pill", target = tostring(PID) })
  check("ally p2 repair_pill target=15: covered",
        G.defend_uncovered_row(state(nil, true), w, info(), alarm_goal()) == false)

  ally(2, { goal = "place_pill_strategic", als = tostring(PID), mx = "125", my = "125" })
  check("ally p2 als=15: covered",
        G.defend_uncovered_row(state(nil, true), w, info(), alarm_goal()) == false)

  ally(2, { goal = "defend_pill", target = "99" })
  check("ally p2 defend_pill on another pill: uncovered",
        G.defend_uncovered_row(state(nil, true), w, info(), alarm_goal()) == true)

  ally(2, { goal = "attack_pill", target = tostring(PID) })
  check("ally p2 attack_pill: uncovered",
        G.defend_uncovered_row(state(nil, true), w, info(), alarm_goal()) == true)

  ally(nil)
  local g = alarm_goal(); g.alarm = nil
  check("non-alarm defend row: false", G.defend_uncovered_row(state(), w, info(), g) == false)
  g = alarm_goal(); g.close_interrupt = true
  check("close-interrupt row: false", G.defend_uncovered_row(state(), w, info(), g) == false)
  check("already defending this pill: false",
        G.defend_uncovered_row(state(alarm_goal()), w, info(), alarm_goal()) == false)
  check("capture_base row: false", G.defend_uncovered_row(state(), w, info(), cap_goal()) == false)

  local saved = C.DEFEND_ALARM_UNCOVERED_NO_HYST
  C.DEFEND_ALARM_UNCOVERED_NO_HYST = false
  check("knob off: false", G.defend_uncovered_row(state(), w, info(), alarm_goal()) == false)
  C.DEFEND_ALARM_UNCOVERED_NO_HYST = saved
end

-- ── 2. capture_base commitment bonus ─────────────────────────────────────
print("2. capture_base_commit_bonus")
do
  local B = C.CAPTURE_BASE_COMMITMENT_BONUS
  local b, why = G.capture_base_commit_bonus(state(), cap_goal())
  check("no shot: 0", b == 0 and why == "no_shot", tostring(b) .. ":" .. tostring(why))

  local st = state(); st._base_commit = { mx = BMX, my = BMY, tick = NOW - 100 }
  local g = cap_goal()
  b, why = G.capture_base_commit_bonus(st, g)
  check("shot at this base 100t ago: bonus", b == B and why == "shot", tostring(b) .. ":" .. tostring(why))
  st.tick = NOW + 5000
  b = G.capture_base_commit_bonus(st, g)
  check("mark kept on the goal after the window", b == B, b)

  st = state(); st._base_commit = { mx = BMX, my = BMY, tick = NOW - C.ATTACK_BASE_COMMIT_TICKS }
  b, why = G.capture_base_commit_bonus(st, cap_goal())
  check("shot exactly ATTACK_BASE_COMMIT_TICKS ago: 0", b == 0 and why == "no_shot", b)

  st = state(); st._base_commit = { mx = 115, my = 109, tick = NOW - 10 }
  b, why = G.capture_base_commit_bonus(st, cap_goal())
  check("shot at a different base: 0", b == 0 and why == "no_shot", tostring(b) .. ":" .. tostring(why))

  g = cap_goal(); g._ab_shot_fired = true
  b, why = G.capture_base_commit_bonus(state(), g)
  check("in-place attack_base -> capture_base with a shell fired: bonus",
        b == B and why == "ab_goal", tostring(b) .. ":" .. tostring(why))

  check("not capture_base: nil", G.capture_base_commit_bonus(state(), alarm_goal()) == nil)

  local saved = C.CAPTURE_BASE_COMMIT_AFTER_SHOT
  C.CAPTURE_BASE_COMMIT_AFTER_SHOT = false
  b, why = G.capture_base_commit_bonus(state(), cap_goal())
  check("knob off: bonus always", b == B and why == "knob_off", tostring(b) .. ":" .. tostring(why))
  C.CAPTURE_BASE_COMMIT_AFTER_SHOT = saved
end

-- ── 3. goal_selection at t=37550 ─────────────────────────────────────────
-- The pool rows go straight into pool_cache. Phase "middle": defend_pill
-- x0.5, distance-attenuated (G.phase_weight_at), capture_base x1.0,
-- influence 0 here. The raw costs are set so the rows match the log:
-- defend base 34.5, capture_base base 62.6.
print("3. goal_selection, t=37550")
local DEF_PW = G.phase_weight_at(C.PHASE_WEIGHTS.middle, require("pool_render").POOL_NAMES[2],
                                 PMX, PMY, info())
local DEF_RAW = 34.5 / DEF_PW
C.WSIM_ENABLED = false   -- no world sim in a unit test
local function run(knob_unc, knob_cb, cur, ally_fields, two_foes, prep)
  local s1, s2 = C.DEFEND_ALARM_UNCOVERED_NO_HYST, C.CAPTURE_BASE_COMMIT_AFTER_SHOT
  C.DEFEND_ALARM_UNCOVERED_NO_HYST, C.CAPTURE_BASE_COMMIT_AFTER_SHOT = knob_unc, knob_cb
  ally(ally_fields and 2 or nil, ally_fields)
  local w = world()
  local st = state(cur or cap_goal(), two_foes)
  st.phase = "middle"
  st.cost_cache, st.builder, st.blocked, st.history = {}, {}, {}, {}
  st.perc.friendly_pills_damaged, st.perc.attackable_pill_count = 1, 0
  st.perc.neutral_base_count, st.perc.hostile_base_count = 0, 1
  st.perc.friendly_base_count, st.perc.dead_neutral_pill_count = 0, 0
  st.perc.threat_at_tank = 0
  st.armour_target, st.shell_target = 40, 20
  st.pool_cache = {
    [2] = { cost = DEF_RAW, goal = alarm_goal(), desc = "defend#15 ALARM" },
    [3] = { cost = 62.6, goal = cap_goal(), desc = "capture_base#14" },
  }
  if prep then prep(st) end
  LOG = {}
  _G.BRAIN_DEBUG_MODE = true
  local ok, res = pcall(G.pick_goal, st, w, info(), false)
  _G.BRAIN_DEBUG_MODE = nil
  C.DEFEND_ALARM_UNCOVERED_NO_HYST, C.CAPTURE_BASE_COMMIT_AFTER_SHOT = s1, s2
  -- ok: res is the picked goal; else the error.
  return ok, ok and res or {}, ok and "" or res
end
local function row(kind)
  for _, l in ipairs(LOG) do
    if l:find("] " .. kind .. "@", 1, true) and l:find("total=", 1, true) then return l end
  end
  return nil
end
local function log_has(s)
  for _, l in ipairs(LOG) do if l:find(s, 1, true) then return l end end
  return nil
end
do
  -- Old rules (both knobs off): the logged numbers, capture_base wins.
  local ok, pick, err = run(false, false)
  check("old: pick_goal ran", ok, err)
  local d = row("defend_pill") or ""
  if HAS_PRINT2 then
    check("old: defend sw 30 + cmt 325", d:find("sw=30.0 cmt=325.0", 1, true) ~= nil, d)
  end
  -- 389.5 here: the log's base 34.5 is rounded (raw 53 x the attenuated pw).
  if HAS_PRINT2 then
    check("old: defend total 389.5 (log 389.4)", d:find("total=389.5", 1, true) ~= nil, d)
  end
  check("old: capture_base kept", pick.kind == "capture_base", pick.kind)

  -- Fix 2 only: no shot at base #14 -> plain commitment 75.
  ok, pick, err = run(false, true)
  d = row("defend_pill") or ""
  if HAS_PRINT2 then
    check("cb only: defend cmt 75 (no 250)", d:find("sw=30.0 cmt=75.0", 1, true) ~= nil, d)
    check("cb only: cbcmt=0:no_shot", d:find("cbcmt=0:no_shot", 1, true) ~= nil, d)
  end
  check("cb only: defend 139.5 still loses", pick.kind == "capture_base", pick.kind)

  -- Both fixes (defaults): defend 34.5 < capture_base 62.6.
  ok, pick, err = run(true, true)
  check("new: pick_goal ran", ok, err)
  d = row("defend_pill") or ""
  if HAS_PRINT2 then
    check("new: defend hyst none:alarm_uncovered sw 0 cmt 0",
          d:find("hyst=none:alarm_uncovered sw=0.0 cmt=0.0", 1, true) ~= nil, d)
    check("new: defend total 34.5", d:find("total=34.5", 1, true) ~= nil, d)
  end
  check("new: defend_pill wins", pick.kind == "defend_pill", pick.kind)
  local l = log_has("DEFEND_UNCOVERED_NO_HYST t=37550 pill#15@129,122 cur=capture_base@137,109 sw_was=30.0 cmt_was=75.0")
  if HAS_PRINT2 then
    check("new: DEFEND_UNCOVERED_NO_HYST logged", l ~= nil, l)
  end

  -- Fix 1 only: the 250 is still there but waived with the rest.
  ok, pick, err = run(true, false)
  l = log_has("DEFEND_UNCOVERED_NO_HYST") or ""
  if HAS_PRINT2 then
    check("unc only: cmt_was 325", l:find("cmt_was=325.0", 1, true) ~= nil, l)
  end
  check("unc only: defend_pill wins", pick.kind == "defend_pill", pick.kind)

  -- An ally on defend_pill for pill #15 (two foes, so the alarm stays on):
  -- normal hysteresis.
  ok, pick, err = run(true, true, nil, { goal = "defend_pill", target = tostring(PID) }, true)
  d = row("defend_pill") or ""
  if HAS_PRINT2 then
    check("ally defend: hyst type sw 30 cmt 75", d:find("hyst=type sw=30.0 cmt=75.0", 1, true) ~= nil, d)
  end
  check("ally defend: no skip log", log_has("DEFEND_UNCOVERED_NO_HYST") == nil)
  check("ally defend: capture_base kept", pick.kind == "capture_base", pick.kind)

  ok, pick, err = run(true, true, nil, { goal = "repair_pill", target = tostring(PID) }, true)
  d = row("defend_pill") or ""
  if HAS_PRINT2 then
    check("ally repair: hyst type", d:find("hyst=type sw=30.0", 1, true) ~= nil, d)
  end

  -- Non-alarm defend row: unchanged.
  do
    local s1 = C.DEFEND_ALARM_UNCOVERED_NO_HYST
    ally(nil)
    local w = world()
    local st2 = state()
    st2.phase = "middle"
    st2.cost_cache, st2.builder, st2.blocked, st2.history = {}, {}, {}, {}
    st2.perc.friendly_pills_damaged, st2.perc.attackable_pill_count = 1, 0
    st2.perc.neutral_base_count, st2.perc.hostile_base_count = 0, 1
    st2.perc.friendly_base_count, st2.perc.dead_neutral_pill_count = 0, 0
    st2.perc.threat_at_tank = 0
    st2.armour_target, st2.shell_target = 40, 20
    local g = alarm_goal(); g.alarm = nil
    st2.pool_cache = {
      [2] = { cost = DEF_RAW, goal = g, desc = "defend#15" },
      [3] = { cost = 62.6, goal = cap_goal(), desc = "capture_base#14" },
    }
    LOG = {}
    _G.BRAIN_DEBUG_MODE = true
    pcall(G.pick_goal, st2, w, info(), false)
    _G.BRAIN_DEBUG_MODE = nil
    d = row("defend_pill") or ""
    if HAS_PRINT2 then
      check("non-alarm defend: hyst type", d:find("hyst=type sw=30.0 cmt=75.0", 1, true) ~= nil, d)
    end
    C.DEFEND_ALARM_UNCOVERED_NO_HYST = s1
  end

  -- Next replan, on defend_pill: capture_base pays switch + commitment and
  -- the ratio bar, so the bot does not flip back.
  ok, pick, err = run(true, true, alarm_goal())
  check("on defend: pick_goal ran", ok, err)
  local c = row("capture_base") or ""
  if HAS_PRINT2 then
    check("on defend: capture_base hyst type", c:find("hyst=type sw=30.0", 1, true) ~= nil, c)
  end
  check("on defend: defend_pill kept", pick.kind == "defend_pill", pick.kind)
  check("on defend: no skip log", log_has("DEFEND_UNCOVERED_NO_HYST") == nil)

  -- The first replan after the switch: commitment 0, capture_base pays
  -- 62.6 + 30 = 92.6 and must beat 34.5 x GOAL_SWITCH_RATIO; it does not.
  ok, pick, err = run(true, true, alarm_goal(), nil, false,
                      function(st) st.goal_set_tick = NOW end)
  c = row("capture_base") or ""
  if HAS_PRINT2 then
    check("fresh defend: capture_base total 92.6", c:find("total=92.6", 1, true) ~= nil, c)
  end
  check("fresh defend: defend_pill kept", pick.kind == "defend_pill", pick.kind)

  -- capture_base after our own attack_base shots on #14 (150 ticks ago),
  -- with an ally on the pill so the defend row pays: the full 325 is back.
  ok, pick, err = run(true, true, nil, { goal = "defend_pill", target = tostring(PID) }, true,
                      function(st) st._base_commit = { mx = BMX, my = BMY, tick = NOW - 150 } end)
  d = row("defend_pill") or ""
  if HAS_PRINT2 then
    check("shot base: defend cmt 325", d:find("sw=30.0 cmt=325.0", 1, true) ~= nil, d)
    check("shot base: cbcmt=250:shot", d:find("cbcmt=250:shot", 1, true) ~= nil, d)
  end

  -- C.DEFEND_ALARM_V2 (2026-12-06): a LOW alarm row (goal.alarm_level =
  -- "low", set only with the knob on) that no ally answers pays
  -- DEFEND_ALARM_V2_LOW_SWITCH_MULT 0.5 x (sw 30 + cmt 75) = 52.5:
  -- 34.5 + 15 + 37.5 = 87.0, so capture_base 62.6 is kept.
  ok, pick, err = run(true, true, nil, nil, false,
                      function(st) st.pool_cache[2].goal.alarm_level = "low" end)
  check("low: pick_goal ran", ok, err)
  d = row("defend_pill") or ""
  if HAS_PRINT2 then
    check("low: hyst half:alarm_low_uncovered sw 15 cmt 37.5",
          d:find("hyst=half:alarm_low_uncovered sw=15.0 cmt=37.5", 1, true) ~= nil, d)
    check("low: defend total 87.0", d:find("total=87.0", 1, true) ~= nil, d)
  end
  check("low: capture_base kept", pick.kind == "capture_base", pick.kind)
  local l = log_has("DEFEND_UNCOVERED_NO_HYST t=37550") or ""
  if HAS_PRINT2 then
    check("low: log says sw 15.0 + cmt 37.5, alarm LOW",
          l:find("-> sw 15.0 + cmt 37.5 (no ally answers the alarm; alarm LOW", 1, true) ~= nil, l)
  end
  -- FULL ("full") is the old waiver.
  ok, pick, err = run(true, true, nil, nil, false,
                      function(st) st.pool_cache[2].goal.alarm_level = "full" end)
  d = row("defend_pill") or ""
  if HAS_PRINT2 then
    check("full: hyst none:alarm_uncovered sw 0 cmt 0",
          d:find("hyst=none:alarm_uncovered sw=0.0 cmt=0.0", 1, true) ~= nil, d)
  end
  check("full: defend_pill wins", pick.kind == "defend_pill", pick.kind)
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
