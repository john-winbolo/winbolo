-- =========================================================================
-- test_send_steer_take.lua -- standalone unit tests (2026-12-14) for the
-- three hvm11 g02 bot0 fixes (brain 44155 and 44904): a quick repair of our
-- pill #2 (115,142) beside enemy pill #4 (116,142) sent the builder during
-- the take of #4, its send-steer lock took the tank off #4 and the take was
-- lost.
--   0. knobs: on by default, off in KEEL and MAST.
--   1. C.SEND_STEER_YIELD_ATTACK_TARGET: a predicted hit from the pill our
--      attack_pill goal shoots tries no steer candidate (refused,
--      nosteer=attack_target); another pill's hit still tries them; knob
--      off: the old steer.
--   2. C.SEND_STEER_DROP_ON_JOB_END: the rung gives the job the lock its
--      send made; the job end and QUICK_REPAIR_ABORT drop that lock (and
--      only that lock); knob off: it holds.
--   3. C.QUICK_REPAIR_NO_NEGATIVE_SCORE: a quick row below score 0 (a 1-hp
--      top-up) is rejected; a positive one is not; knob off: it sends.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_send_steer_take.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local LOG = {}
local function cap(...)
  local t = {}
  for i = 1, select("#", ...) do t[#t + 1] = tostring((select(i, ...))) end
  LOG[#LOG + 1] = table.concat(t, "")
end
package.loaded["print2"] = setmetatable({ set_tick = function() end },
  { __call = function(_, ...) cap(...) end })
_G.print2 = cap
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = function() return os.clock() * 1e6 end
_G.BRAIN_TICKS_PER_SEC = _G.BRAIN_TICKS_PER_SEC or 50
_G.KIND_NORMAL = 0
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE = 1
_G.BUILDMODE_PBOX = 3
_G.BUILDMODE_FARM = 1
_G.get_terrain = function() return 4 end
_G.cpf_lgm_travel_ticks_map = function(fx, fy, tx, ty)
  return (math.abs(fx - tx) + math.abs(fy - ty)) * 16
end
if not math.atan2 then math.atan2 = function(y, x) return math.atan(y, x) end end

local C      = require("constants")
local U      = require("util")
local danger = require("danger")
local threat = require("threat")
local QR     = require("quick_repair")
local BP     = require("builder_pool")
local AS     = require("ally_state")
AS.init()
threat.at = function() return 0 end
U.ttype = function() return C.T_GRASS end

local HAS_LOGS
do
  local f = io.open("danger.lua", "r")
  local src = f and f:read("*a") or ""
  if f then f:close() end
  HAS_LOGS = src:find("print2(", 1, true) ~= nil   -- opt/ strips every call
end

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
local function check_log(name, pat)
  if not HAS_LOGS then return end
  local s = logged(pat)
  check(name, s ~= nil, s or "no line")
end

-- ── 0. knobs ─────────────────────────────────────────────────────────────
print("0. knobs")
for _, k in ipairs({ "SEND_STEER_YIELD_ATTACK_TARGET", "SEND_STEER_DROP_ON_JOB_END",
                     "QUICK_REPAIR_NO_NEGATIVE_SCORE" }) do
  check(k .. " on", C[k] == true)
  check(k .. " keel off", C.PRESETS.keel[k] == false)
  check(k .. " mast off", C.PRESETS.mast[k] == false)
end

-- The g02 moment: tank (110,137) in shoot_pill on enemy pill #4 (116,142).
local INFO = { armour = 40, man_status = C.LGM_INTANK, tankx = 110 * 256 + 128,
               tanky = 137 * 256 + 128, inboat = false, trees = 10, player_number = 0 }
local function take_state()
  return { tick = 44155, player_number = 0,
           goal = { kind = "attack_pill", target_id = 4, mx = 116, my = 142,
                    substate = "shoot_pill" } }
end
local W = { pills = { [4] = { mx = 116, my = 142, owner = "hostile", health = 5 },
                      [9] = { mx = 104, my = 130, owner = "hostile", health = 15 } },
            pill_at = {} }

-- ── 1. SEND_STEER_YIELD_ATTACK_TARGET ────────────────────────────────────
print("1. SEND_STEER_YIELD_ATTACK_TARGET")
do
  local real = danger.pill_shot_predict
  local calls, hit_pill = 0, 4
  danger.pill_shot_predict = function()
    calls = calls + 1
    return { hit = { how = "tank_near", pill = hit_pill, f = 198, t = 250 }, n = 11, trip = 299 }
  end
  local st = take_state()
  check("target pill: shooter_is_attack_target", danger.shooter_is_attack_target(st, 4))
  check("other pill: not the target", not danger.shooter_is_attack_target(st, 9))
  -- Hit from the target pill: refused, no candidates.
  LOG = {}
  local res = danger.pill_send_check(st, W, INFO, 44155, "pool:topup", "topup", 115, 142)
  check("target hit: refused", res.hit ~= nil and res.steer == nil)
  check("target hit: res.atk_target", res.atk_target == true)
  check("target hit: one prediction (no candidates)", calls == 1, calls)
  check("target hit: no send-steer lock", st._send_steer == nil)
  check_log("target hit: log nosteer=attack_target",
            "^BUILDER_PILL_SHOT_PRED t=44155 refuse site=pool:topup job=topup dest=%(115,142%) pill=#4 .* nosteer=attack_target$")
  -- Hit from another pill: candidates are tried (the old steer).
  calls, hit_pill = 0, 9
  st = take_state()
  res = danger.pill_shot_steer(st, W, INFO, 44155, 115, 142, "topup")
  check("other pill: no atk_target", res.atk_target == nil)
  check("other pill: candidates tried", calls > 1 and res.cands ~= nil, calls)
  -- Not attacking that pill (goal on pill #9): the target rule does not apply.
  calls, hit_pill = 0, 4
  st = take_state(); st.goal.target_id = 9
  res = danger.pill_shot_steer(st, W, INFO, 44155, 115, 142, "topup")
  check("goal on #9, hit from #4: candidates tried", res.atk_target == nil and calls > 1, calls)
  -- Knob off: the old steer on the target's hit.
  C.SEND_STEER_YIELD_ATTACK_TARGET = false
  calls = 0
  st = take_state()
  res = danger.pill_shot_steer(st, W, INFO, 44155, 115, 142, "topup")
  check("knob off: candidates tried", res.atk_target == nil and calls > 1, calls)
  C.SEND_STEER_YIELD_ATTACK_TARGET = true
  danger.pill_shot_predict = real
end

-- ── 2. SEND_STEER_DROP_ON_JOB_END ────────────────────────────────────────
print("2. SEND_STEER_DROP_ON_JOB_END")
local function lock(t0, site)
  return { mx = 107, my = 134, until_t = t0 + 250, t0 = t0, lag = 0, site = site,
           path = { 110, 137, 107, 134 },
           goal = { kind = "goto_tile", mx = 107, my = 134, target_id = -1, _send_steer = true } }
end
local function quick_row()
  return { type = "topup", id = 2, mx = 115, my = 142, hp = 10, quick = true,
           out_ticks = 137, trip = 294, score = 76 }
end
local function bp_of(row)
  return { dispatch = row, owner_kind = "attack_pill", owner_mode = "suppressed", rows = { row } }
end
do
  -- The rung hands the job the lock this tick's send made.
  local st = take_state()
  st._send_steer = lock(44155, "pool:topup")
  st._builder_pool = bp_of(quick_row())
  local cmd = BP.rung(st, W, INFO, 44155)
  check("rung: command", cmd ~= nil and cmd.x == 115 and cmd.y == 142)
  check("rung: job.steer is the lock", st._bp_job and st._bp_job.steer == st._send_steer)
  -- A lock from an earlier tick or another site is not the job's.
  local st2 = take_state()
  st2._send_steer = lock(44100, "pool:topup")
  st2._builder_pool = bp_of(quick_row())
  BP.rung(st2, W, INFO, 44155)
  check("rung: old lock not taken", st2._bp_job and st2._bp_job.steer == nil)
  local st3 = take_state()
  st3._send_steer = lock(44155, "trepair")
  st3._builder_pool = bp_of(quick_row())
  BP.rung(st3, W, INFO, 44155)
  check("rung: other site's lock not taken", st3._bp_job and st3._bp_job.steer == nil)

  -- QUICK_REPAIR_ABORT drops the job's lock (the g02 44179 moment).
  local real_fc, real_sw = QR.fire_conflict, QR.stay_window
  QR.fire_conflict = function() return { pill = 4, fire = 44190, at = 44200, how = "builder", target = true } end
  QR.stay_window = function(t) return t, t + 20 end
  local function out_state()
    local s = take_state()
    s._send_steer = lock(44155, "pool:topup")
    s._bp_job = { type = "topup", mx = 115, my = 142, quick = true, arrive_tick = 44292,
                  steer = s._send_steer }
    return s
  end
  local OUT = { armour = 40, man_status = C.LGM_MOVING, tankx = INFO.tankx, tanky = INFO.tanky,
                man_x = 112 * 256, man_y = 140 * 256, inboat = false }
  LOG = {}
  local s = out_state()
  QR.outbound_check(s, W, OUT, 44179, s.goal, nil, {})
  check("abort: QUICK_REPAIR_ABORT logged", not HAS_LOGS or logged("^QUICK_REPAIR_ABORT t=44179 ") ~= nil)
  check("abort: lock dropped", s._send_steer == nil)
  check_log("abort: SEND_STEER_DROP why=qr_abort",
            "^SEND_STEER_DROP t=44179 why=qr_abort lock=%(107,134%)@44405 from=44155 job=topup@%(115,142%)")
  -- Knob off: the lock holds (the bug).
  C.SEND_STEER_DROP_ON_JOB_END = false
  s = out_state()
  QR.outbound_check(s, W, OUT, 44179, s.goal, nil, {})
  check("knob off: abort keeps the lock", s._send_steer ~= nil and s._bp_job._qr_abort ~= nil)
  C.SEND_STEER_DROP_ON_JOB_END = true
  QR.fire_conflict, QR.stay_window = real_fc, real_sw

  -- Job end: the job's lock goes; another lock stays.
  LOG = {}
  s = out_state()
  check("job end: drop_job_steer drops it", danger.drop_job_steer(s, s._bp_job, 44222, "job_end"))
  check("job end: lock gone", s._send_steer == nil)
  check_log("job end: SEND_STEER_DROP why=job_end", "^SEND_STEER_DROP t=44222 why=job_end ")
  s = out_state()
  local other = lock(44200, "trepair")
  s._send_steer = other
  check("job end: another lock is kept", not danger.drop_job_steer(s, s._bp_job, 44222, "job_end")
        and s._send_steer == other)
  -- update_job's end path (the builder is home, the pill is full).
  s = out_state()
  s._bp_job.claim_tick, s._bp_job.dispatch_tick = 44155, 44155
  s._bp_job.reached = true
  local HOME = { armour = 40, man_status = C.LGM_INTANK, tankx = INFO.tankx, tanky = INFO.tanky,
                 inboat = false, trees = 6, player_number = 0 }
  local Wfull = { pills = { [2] = { mx = 115, my = 142, owner = "friendly", health = 15 } }, pill_at = {} }
  BP.update_job(s, Wfull, HOME, 44450)
  check("update_job end: job closed", s._bp_job == nil)
  check("update_job end: lock gone", s._send_steer == nil)
end

-- ── 3. QUICK_REPAIR_NO_NEGATIVE_SCORE ────────────────────────────────────
print("3. QUICK_REPAIR_NO_NEGATIVE_SCORE")
do
  local real_trip, real_fd = BP.lgm_trip, BP.front_distance
  BP.lgm_trip = function() return 137, 300, nil end      -- trip cost 0.25 x 300 = 75
  BP.front_distance = function() return 0 end
  local QCTX = { ok = true, reserve = 0, waive_min = true, not_idle = true }
  local function scored(hp)
    local st = take_state()
    local w = { pills = { [2] = { mx = 115, my = 142, owner = "friendly", health = hp } },
                bases = {}, pill_at = {} }
    local row = { type = "topup", id = 2, mx = 115, my = 142, hp = hp, missing = 15 - hp,
                  own = "friendly", dist = 7, quick = true }
    BP.score_row(st, w, INFO, 44904, row, QCTX)
    return row
  end
  local r = scored(14)
  check("1 missing: score < 0", r.score and r.score < 0, r.score)
  check("1 missing: rejected quick_negative_score",
        r.reject and r.reject:find("^quick_negative_score") ~= nil, r.reject)
  r = scored(10)
  check("5 missing: score > 0", r.score and r.score > 0, r.score)
  check("5 missing: not rejected for score",
        not (r.reject and r.reject:find("score")), r.reject)
  C.QUICK_REPAIR_NO_NEGATIVE_SCORE = false
  r = scored(14)
  check("knob off: 1 missing not rejected for score",
        not (r.reject and r.reject:find("score")), r.reject)
  C.QUICK_REPAIR_NO_NEGATIVE_SCORE = true
  BP.lgm_trip, BP.front_distance = real_trip, real_fd
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
