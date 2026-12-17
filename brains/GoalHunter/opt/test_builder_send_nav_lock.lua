-- =========================================================================
-- test_builder_send_nav_lock.lua -- standalone unit tests (2026-12-11) for
-- C.BUILDER_SEND_NAV_LOCK_GUARD: the send-steer nav lock that froze bot2.
-- g06 (hvm1211, brain 7f727bdcb) bot2, brain t=7278: a road repair send
-- with pill shots on the nav path locked the tank on the c-sim track to
-- (137,119) until t=7515. The track came from the attack_pill chain (the
-- tank's own square); the capture_pill #12 search was still running. The
-- tank stood 237 ticks and pill #3 hit it at t=7360 (15 -> 10) and t=7464
-- (10 -> 5).
--   0. knob: on by default, off in KEEL and MAST.
--   1. knob off: the stale chain makes the lock, and the replay holds it
--      237 ticks to t=7515 (the bug).
--   2. knob on: the stale chain gives no track, so no lock is made.
--   3. knob on, a chain of the current goal: the lock is made and ends at
--      the t=7360 hit (why=armour).
--   4. knob on: a replan to another goal at t=7279 ends it (why=goal); the
--      same goal picked again (a new table) does not.
--   5. send_steer_end keeps the old ends: window and builder home.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_builder_send_nav_lock.lua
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

-- The c-sim track at t=7278 (BPSP_NAV, every 4th tick, world units):
-- from (137.2,118.4) it stops in (137,119) after about 64 ticks.
local P4 = {
  {35136,30303},{35175,30342},{35210,30377},{35235,30414},{35251,30453},{35259,30490},
  {35259,30525},{35253,30554},{35242,30578},{35234,30594},{35220,30608},{35207,30617},
  {35193,30623},{35168,30627},{35143,30627},{35116,30621},{35087,30609},{35073,30600},
  {35073,30600},{35073,30600},{35073,30600},{35073,30600},{35073,30600},{35073,30600},
  {35073,30600},{35073,30600},{35073,30600},{35073,30600},{35073,30600},{35073,30600},
  {35073,30600},{35073,30600},{35073,30600},{35073,30600},{35073,30600},{35073,30600},
  {35073,30600},{35073,30522},{35073,30499},{35073,30493},{35073,30493},{35073,30493},
  {35073,30493},{35073,30493},{35073,30493},{35073,30493},{35073,30493},{35073,30493},
  {35073,30493},{35073,30493},{35073,30493},{35073,30493},{35073,30493},{35073,30493},
  {35073,30493},{35073,30493},{35073,30493},{35073,30493},{35073,30493},
}
local PTS = {}
for t = 1, 4 * #P4 do
  local p = P4[math.floor((t - 1) / 4) + 1]
  PTS[2 * t - 1], PTS[2 * t] = p[1], p[2]
end
local NPTS = 4 * #P4                      -- 236 ticks

-- The send check's prediction, as at t=7278: no hit, no close shell on
-- him, two pill shots predicted, the 237-tick road trip; the track is our
-- real our_track_long (stubbed only through danger._test_track).
danger.pill_shot_steer = function(state, world, info, now, mx, my, job)
  local n, trk = danger.our_track_long(world, info, 237)
  return { n = 2, trk = trk, trk_n = n, trip = 237, lag = 0, steer_ticks = 0 }
end

local WORLD = { pills = {} }
local function info_at(t)
  return { tankx = 35136, tanky = 30303, player_number = 2, inboat = false,
           armour = (t < 7360) and 15 or ((t < 7464) and 10 or 5),
           man_status = (t < 7280) and C.LGM_INTANK or 2, objects = {} }
end
-- The brain at t=7278: the kill handoff made the goal capture_pill #12;
-- the chain is still the attack_pill #12 one unless fresh.
local function state_at(fresh)
  local chain = { 137, 118, 137, 119 }
  local st = { tick = 7278, goal = { kind = "capture_pill", target_id = 12, mx = 129, my = 122 },
               pf = { path_chain = chain, dest_mx = 129, dest_my = 122,
                      chain_goal_kind = fresh and "capture_pill" or "attack_pill",
                      chain_goal_tid = 12 } }
  danger._test_track(st, NPTS, PTS)
  return st
end
local function send(st)
  return danger.pill_send_check(st, WORLD, info_at(7278), 7278, "trepair", "road", 134, 119)
end
-- Replay ticks 7279.. as steering.lua does: the lock ends on any why.
-- replan(t, st) may change st.goal. Returns the end tick and why.
local function replay(st, replan)
  for t = 7279, 7600 do
    st.tick = t
    if replan then replan(t, st) end
    local why = danger.send_steer_end(st, info_at(t), t)
    if why then st._send_steer = nil; return t, why end
  end
  return nil, "held"
end

-- ── 0. knob ──────────────────────────────────────────────────────────────
print("0. knob")
check("BUILDER_SEND_NAV_LOCK_GUARD default true", C.BUILDER_SEND_NAV_LOCK_GUARD == true)
check("PRESETS.keel off", C.PRESETS.keel.BUILDER_SEND_NAV_LOCK_GUARD == false)
check("PRESETS.mast off", C.PRESETS.mast.BUILDER_SEND_NAV_LOCK_GUARD == false)
check("steer paths on (the lock needs them)", (C.BUILDER_SEND_STEER_PATHS or 0) >= 1)

-- ── 1. knob off: the bug ─────────────────────────────────────────────────
print("1. knob off: g06 t=7278 lock held 237 ticks")
do
  LOG = {}
  C.BUILDER_SEND_NAV_LOCK_GUARD = false
  local st = state_at(false)
  send(st)
  local ss = st._send_steer
  check("lock made", ss ~= nil and ss.nav == true)
  check("lock square (137,119), the tank's own", ss and ss.mx == 137 and ss.my == 119,
        ss and (ss.mx .. "," .. ss.my))
  check("until t=7515", ss and ss.until_t == 7515, ss and ss.until_t)
  local t, why = replay(st)
  check("held to t=7515 through both hits (237 ticks)", t == 7515 and why == "window",
        tostring(t) .. " " .. why)
  check("no drop log", logged("SEND_STEER_DROP") == nil)
  C.BUILDER_SEND_NAV_LOCK_GUARD = true
end

-- ── 2. knob on: no track from the stale chain, no lock ───────────────────
print("2. knob on: stale chain")
do
  LOG = {}
  local st = state_at(false)
  local n = danger.our_track_long(WORLD, info_at(7278), 237)
  check("our_track_long: no track", n == 0, n)
  if HAS_PRINT2 then
    check("TRACK_STALE_CHAIN log",
          logged("^TRACK_STALE_CHAIN t=7278 chain=attack_pill#12 goal=capture_pill#12 %-> no track") ~= nil, LOG[1])
  end
  send(st)
  check("no lock", st._send_steer == nil)
end

-- ── 3. knob on, fresh chain: the hit ends the lock ───────────────────────
print("3. knob on: fresh chain, lock ends at the t=7360 hit")
do
  LOG = {}
  local st = state_at(true)
  check("our_track_long: the track", danger.our_track_long(WORLD, info_at(7278), 237) == NPTS)
  send(st)
  check("lock made", st._send_steer ~= nil and st._send_steer.arm0 == 15)
  local t, why = replay(st)
  check("ends at t=7360, why=armour", t == 7360 and why == "armour", tostring(t) .. " " .. why)
  if HAS_PRINT2 then
    check("drop log", logged("^SEND_STEER_DROP t=7360 why=armour lock=%(137,119%)@7515 from=7278 "
                             .. "goal=capture_pill#12%->capture_pill#12 armour=15%->10$") ~= nil, LOG[#LOG])
  end
end

-- ── 4. knob on: a replan to another goal ends it ─────────────────────────
print("4. knob on: replan at t=7279")
do
  LOG = {}
  local st = state_at(true)
  send(st)
  local t, why = replay(st, function(tk, s)
    if tk == 7279 then s.goal = { kind = "refuel_at_base", target_id = 13, mx = 143, my = 115 } end
  end)
  check("another goal: ends at t=7279, why=goal", t == 7279 and why == "goal", tostring(t) .. " " .. why)
  if HAS_PRINT2 then
    check("drop log", logged("^SEND_STEER_DROP t=7279 why=goal .* goal=capture_pill#12%->refuel_at_base#13") ~= nil,
          LOG[#LOG])
  end
  st = state_at(true)
  send(st)
  t, why = replay(st, function(tk, s)
    if tk == 7279 then s.goal = { kind = "capture_pill", target_id = 12, mx = 129, my = 122 } end
  end)
  check("same goal, new table: not a goal end (armour at 7360)", t == 7360 and why == "armour",
        tostring(t) .. " " .. why)
  st = state_at(true)
  send(st)
  t, why = replay(st, function(tk, s)
    if tk == 7279 then s.goal = { kind = "capture_pill", target_id = 13, mx = 130, my = 122 } end
  end)
  check("same kind, other target: ends at t=7279", t == 7279 and why == "goal", tostring(t) .. " " .. why)
end

-- ── 5. the old ends ──────────────────────────────────────────────────────
print("5. window and builder home")
do
  local st = { tick = 100, goal = { kind = "capture_pill", target_id = 1 },
               _send_steer = { until_t = 150, t0 = 100, lag = 0, arm0 = 40,
                               goal_at = { kind = "capture_pill", target_id = 1 } } }
  local i = { armour = 40, man_status = 2 }
  check("holds at t=149", danger.send_steer_end(st, i, 149) == nil)
  check("window at t=150", danger.send_steer_end(st, i, 150) == "window")
  i.man_status = C.LGM_INTANK
  check("builder in at t=104: holds (command delay)", danger.send_steer_end(st, i, 104) == nil)
  check("builder in at t=105: home", danger.send_steer_end(st, i, 105) == "home")
  check("no lock: none", danger.send_steer_end({}, i, 105) == "none")
  C.BUILDER_SEND_NAV_LOCK_GUARD = false
  i.man_status, i.armour = 2, 5
  check("knob off: a hit does not end it", danger.send_steer_end(st, i, 120) == nil)
  C.BUILDER_SEND_NAV_LOCK_GUARD = true
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
