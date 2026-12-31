-- =========================================================================
-- test_send_steer_swerve.lua -- standalone unit tests (2026-12-12) for
-- C.SEND_STEER_YIELD_SWERVE and C.SEND_STEER_FOLLOW_AHEAD.
-- g13n np9 (neutralpair_g13n_drive_on), brain t=1,712: the defensive swerve
-- armed. At t=1,717 a builder topup send needed a steer candidate (to
-- (145,115)); its send-steer lock took the steering from the swerve. The
-- lock's track went (136,119) (135,119) (136,119) (136,118) ..., so the
-- follow pick aimed at the tank's own square and the tank braked there
-- until the armour drop at t=1,767. Six pill shells hit it; it died at
-- t=1,814.
--   0. knobs: on by default, off in KEEL and MAST.
--   1. follow, knob off: the np9 track aims at (136,119), the tank's square
--      (the bug).
--   2. follow, knob on: it aims past the tank's square, and the search
--      keeps its place on the track.
--   3. yield, knob on: a lock ends when a swerve runs (why=swerve); a
--      steer send during a swerve tries no candidate.
--   4. yield, knob off: the lock holds during the swerve.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_send_steer_swerve.lua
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
_G.clock_us = function() return os.clock() * 1e6 end
_G.BRAIN_TICKS_PER_SEC = _G.BRAIN_TICKS_PER_SEC or 50
_G.KIND_NORMAL = 0
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE = 1
_G.get_terrain = function() return 4 end
if not math.atan2 then math.atan2 = function(y, x) return math.atan(y, x) end end

local C      = require("constants")
local danger = require("danger")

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
local function logged(pat)
  for _, s in ipairs(LOG) do if s:find(pat) then return s end end
  return nil
end

-- The np9 lock's track squares at t=1,717 (BPSP_CAND i=1, deduped).
local P = { 136,119, 135,119, 136,119, 136,118, 137,118, 138,118, 139,118,
            140,118, 141,117, 141,116, 140,116, 140,117, 139,117, 139,118 }

-- ── 0. knobs ─────────────────────────────────────────────────────────────
print("0. knobs")
check("YIELD_SWERVE on", C.SEND_STEER_YIELD_SWERVE == true)
check("FOLLOW_AHEAD on", C.SEND_STEER_FOLLOW_AHEAD == true)
check("keel YIELD off", C.PRESETS.keel.SEND_STEER_YIELD_SWERVE == false)
check("keel FOLLOW off", C.PRESETS.keel.SEND_STEER_FOLLOW_AHEAD == false)
check("mast YIELD off", C.PRESETS.mast.SEND_STEER_YIELD_SWERVE == false)
check("mast FOLLOW off", C.PRESETS.mast.SEND_STEER_FOLLOW_AHEAD == false)

-- ── 1. follow, knob off ──────────────────────────────────────────────────
print("1. follow, knob off (the bug)")
do
  C.SEND_STEER_FOLLOW_AHEAD = false
  local ss = {}
  for _ = 1, 3 do
    local j = danger.send_steer_follow(ss, P, 136, 119)
    check("aims at the tank's own square (136,119)", P[j] == 136 and P[j + 1] == 119,
          P[j] .. "," .. P[j + 1])
  end
  C.SEND_STEER_FOLLOW_AHEAD = true
end

-- ── 2. follow, knob on ───────────────────────────────────────────────────
print("2. follow, knob on")
do
  local ss = {}
  local j = danger.send_steer_follow(ss, P, 136, 119)
  check("from (136,119): aims at (136,118)", P[j] == 136 and P[j + 1] == 118,
        P[j] .. "," .. P[j + 1])
  j = danger.send_steer_follow(ss, P, 136, 118)
  check("on (136,118): aims at (138,118)", P[j] == 138 and P[j + 1] == 118,
        P[j] .. "," .. P[j + 1])
  check("place kept: ss.bj = 7", ss.bj == 7, ss.bj)
  -- Back on (136,119) (the tank slid): the search starts at its place, so
  -- the target does not go back up the track.
  j = danger.send_steer_follow(ss, P, 136, 119)
  check("slid back to (136,119): still aims at (138,118)", P[j] == 138 and P[j + 1] == 118,
        P[j] .. "," .. P[j + 1])
  -- The track's last square: the target stays on it.
  j = danger.send_steer_follow(ss, P, 139, 117)
  check("at the end: aims at the last square", j == #P - 1, j)
  -- A track with only the tank's square left: the last square.
  local ss2 = {}
  j = danger.send_steer_follow(ss2, { 136,119, 136,119 }, 136, 119)
  check("short track: last square", j == 3, j)
end

-- ── 3. yield, knob on ────────────────────────────────────────────────────
local function swerve_state(sub)
  return { tick = 1717,
           goal = { kind = "attack_pill", target_id = 12, mx = 129, my = 122, substate = sub },
           _send_steer = { until_t = 1906, t0 = 1717, lag = 0, arm0 = 30, mx = 145, my = 115,
                           goal_at = { kind = "attack_pill", target_id = 12, mx = 129, my = 122 } } }
end
local INFO = { armour = 30, man_status = 2, tankx = 34834, tanky = 30584, inboat = false }
print("3. yield, knob on")
do
  local st = swerve_state("shoot_pill")
  check("shoot_pill: the lock holds", danger.send_steer_end(st, INFO, 1718) == nil)
  st.goal.substate = "swerve"
  LOG = {}
  check("swerve: ends why=swerve", danger.send_steer_end(st, INFO, 1718) == "swerve")
  if HAS_PRINT2 then
    check("SEND_STEER_DROP why=swerve logged", logged("SEND_STEER_DROP t=1718 why=swerve") ~= nil)
  end
  -- A steer send during the swerve: no candidate is tried.
  local calls = 0
  local real = danger.pill_shot_predict
  danger.pill_shot_predict = function()
    calls = calls + 1
    return { hit = { how = "pill", pill = 12 }, n = 1 }
  end
  local res = danger.pill_shot_steer(st, { pills = {} }, INFO, 1717, 133, 121, "topup")
  check("refused, no steer", res.hit ~= nil and res.steer == nil)
  check("res.swerve set", res.swerve == true)
  check("one prediction (no candidates)", calls == 1, calls)
  st.goal.substate = "shoot_pill"
  res = danger.pill_shot_steer(st, { pills = {} }, INFO, 1717, 133, 121, "topup")
  check("not swerving: res.swerve nil", res.swerve == nil)
  danger.pill_shot_predict = real
end

-- ── 4. yield, knob off ───────────────────────────────────────────────────
print("4. yield, knob off")
do
  C.SEND_STEER_YIELD_SWERVE = false
  local st = swerve_state("swerve")
  check("swerve: the lock holds", danger.send_steer_end(st, INFO, 1718) == nil)
  local real = danger.pill_shot_predict
  danger.pill_shot_predict = function() return { hit = { how = "pill", pill = 12 }, n = 1 } end
  local res = danger.pill_shot_steer(st, { pills = {} }, INFO, 1717, 133, 121, "topup")
  check("steer send not blocked (res.swerve nil)", res.swerve == nil)
  danger.pill_shot_predict = real
  C.SEND_STEER_YIELD_SWERVE = true
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
