-- =========================================================================
-- test_repo_approval_switch.lua -- standalone unit tests (2026-12-05) for
-- C.REPO_APPROVAL_SWITCH (reposition_vote.lua). Case: debug session
-- 20261205_145101_4_shakedown_bcb bot0: the vote on #2 passed at 87402, the
-- bid then won the pool for #10, but the held #2 approval kept the OPEN gate
-- shut, so "BID TIMEOUT pill#10" fired twice, each with the 1500-tick fail
-- cooldown.
--   (a) a won bid for another pill drops the held approval and opens the
--       vote for the new pill in the same pass;
--   (b) a BID TIMEOUT with no vote opened, because of our own block, leaves
--       _repo_fail_tick unchanged; after a real open vote it is still set.
--
-- Run from this directory:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_repo_approval_switch.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
local function cap(s) LOG[#LOG + 1] = tostring(s) end
package.loaded["print2"] = cap
_G.print2 = cap

local C  = require("constants")
local RV = require("reposition_vote")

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
  for _, l in ipairs(LOG) do if l:find(pat) then return true end end
  return false
end

print("0. knobs")
check("REPO_APPROVAL_SWITCH default true", C.REPO_APPROVAL_SWITCH == true, C.REPO_APPROVAL_SWITCH)
check("PRESETS.keel REPO_APPROVAL_SWITCH = false", C.PRESETS.keel.REPO_APPROVAL_SWITCH == false, C.PRESETS.keel.REPO_APPROVAL_SWITCH)
check("PRESETS.mast REPO_APPROVAL_SWITCH = false", C.PRESETS.mast.REPO_APPROVAL_SWITCH == false, C.PRESETS.mast.REPO_APPROVAL_SWITCH)

local NOW = 89385
local function pill(x, y) return { owner = "friendly", mx = x, my = y, health = 15, in_tank = false } end
local function world() return { tick = NOW, pills = { [2] = pill(120, 110), [10] = pill(128, 118) } } end
local function info()
  return { player_number = 0, man_status = C.LGM_INTANK, inboat = false,
           shells = 40, trees = 40, carried_pills = 0, players = {} }
end
-- Held approval for #2 (passed at 87402); the bid for #10 holds the pool.
local function state_held()
  return {
    tick = NOW, phase = "mid",
    goal = { kind = "capture_pill", reposition = true, target_id = 10, mx = 128, my = 118 },
    _repo_candidate = { pid = 10, mx = 128, my = 118, score = 50 },
    _repo_approved_pid = 2, _repo_approved_tick = 87402, _repo_approved_used = 100,
    _repos_guard = { [110 * 256 + 120] = NOW + 300 },
  }
end

print("1. (a) knob on: held #2 + won pool #10")
C.REPO_APPROVAL_SWITCH = true
do
  LOG = {}
  local st, w = state_held(), world()
  RV.update(st, w, info(), NOW)
  check("approval #2 cleared", st._repo_approved_pid == nil, st._repo_approved_pid)
  check("vote open for #10", st._repo_my_vote and st._repo_my_vote.pid == 10,
        st._repo_my_vote and st._repo_my_vote.pid)
  check("rvo #10 queued", st._repo_outbox and st._repo_outbox[1] and st._repo_outbox[1]:find("^/info rvo 10 ") ~= nil,
        st._repo_outbox and st._repo_outbox[1])
  if HAS_PRINT2 then
    check("log: approval pill#2 dropped for pill#10", logged("approval pill#2 dropped for pill#10"), "")
    check("log: REPO_VOTE_TBL ev=dropped pid=2", logged("REPO_VOTE_TBL t=%d+ ev=dropped pid=2 "), "")
  end
  check("no recent-memory for #2", st._repo_last_seen_tick == nil, st._repo_last_seen_tick)
  check("no rvx broadcast", not (st._repo_outbox[1] or ""):find("rvx") and st._repo_outbox[2] == nil,
        st._repo_outbox[2])
  check("guard on #2 tile cleared", st._repos_guard[110 * 256 + 120] == nil, st._repos_guard[110 * 256 + 120])
  check("bid marked opened", st._repo_bid_opened == 10, st._repo_bid_opened)
  -- held approval for the SAME pill as the bid: untouched
  local st2 = state_held(); st2._repo_approved_pid = 10
  RV.update(st2, world(), info(), NOW)
  check("approval for the bid pill itself kept", st2._repo_approved_pid == 10, st2._repo_approved_pid)
  -- gate fails for another reason (fail cooldown): still dropped, no vote
  local st3 = state_held(); st3._repo_fail_tick = NOW - 100
  RV.update(st3, world(), info(), NOW)
  check("fail cooldown: approval still dropped", st3._repo_approved_pid == nil, st3._repo_approved_pid)
  check("fail cooldown: no vote opened", st3._repo_my_vote == nil, st3._repo_my_vote)
end

print("2. (a) knob off: old behaviour")
C.REPO_APPROVAL_SWITCH = false
do
  LOG = {}
  local st = state_held()
  RV.update(st, world(), info(), NOW)
  check("approval #2 kept", st._repo_approved_pid == 2, st._repo_approved_pid)
  check("no vote opened", st._repo_my_vote == nil, st._repo_my_vote)
  check("no drop log", not logged("dropped for pill"), "")
end

-- Drive a bid to its timeout: check_bid_timeout first, then update, as init.lua.
local LIMIT = (C.REPOSITION_VOTE_WINDOW_TICKS or 25) + (C.REPOSITION_VOTE_BID_TIMEOUT_MARGIN or 15)
local function run_bid(st, w, t0, ticks)
  local fired = nil
  for t = t0, t0 + ticks do
    st.tick = t; w.tick = t
    if RV.check_bid_timeout(st, w, t) then fired = t; break end
    RV.update(st, w, info(), t)
  end
  return fired
end

print("3. (b) knob on: timeout with no vote opened (own block)")
C.REPO_APPROVAL_SWITCH = true
do
  LOG = {}
  -- our own vote pending on another pill (#2) keeps the gate shut; the
  -- vote window never resolves because a silent ally is assumed (fixed open_tick
  -- refresh each tick stands in for a stuck vote).
  local st, w = state_held(), world()
  st._repo_approved_pid = nil
  st._repo_fail_tick = 1234
  st._repo_active = { pid = 2, from = 1, tick = NOW + 10000 }   -- ally vote held open
  local fired = run_bid(st, w, NOW, LIMIT + 5)
  check("BID TIMEOUT fired", fired ~= nil, fired)
  check("_repo_fail_tick unchanged", st._repo_fail_tick == 1234, st._repo_fail_tick)
  if HAS_PRINT2 then
    check("log says no fail cooldown", logged("BID TIMEOUT pill#10 .*no fail cooldown"), "")
  end
  check("marks cleared", st._repo_bid_opened == nil and st._repo_bid_selfblock == nil, st._repo_bid_selfblock)
end

print("4. (b) knob on: timeout after a real open vote keeps the cooldown")
do
  LOG = {}
  local st, w = state_held(), world()
  st._repo_approved_pid = nil
  -- the vote opens on the first update; an ally's NO makes it fail at resolve
  -- (fail cooldown), the bid stays and later times out.
  local fired = nil
  for t = NOW, NOW + 3 * LIMIT do
    st.tick = t; w.tick = t
    if RV.check_bid_timeout(st, w, t) then fired = t; break end
    RV.update(st, w, info(), t)
    if st._repo_my_vote then
      st._repo_rx_votes = { [1] = { pid = 10, tick = t, no = true } }
    end
  end
  if HAS_PRINT2 then
    check("vote was opened", st._repo_bid_opened == nil and logged("OPEN pill#10"), "")
  end
  check("BID TIMEOUT fired", fired ~= nil, fired)
  check("_repo_fail_tick = timeout tick", st._repo_fail_tick == fired, st._repo_fail_tick)
end

print("5. (b) knob on: timeout blocked by fail cooldown only (not own block)")
do
  LOG = {}
  local st, w = state_held(), world()
  st._repo_approved_pid = nil
  st._repo_fail_tick = NOW - 10
  local fired = run_bid(st, w, NOW, LIMIT + 5)
  check("BID TIMEOUT fired", fired ~= nil, fired)
  check("_repo_fail_tick reset to timeout tick", st._repo_fail_tick == fired, st._repo_fail_tick)
end

print("6. (b) knob off: own-block timeout sets the cooldown (old)")
C.REPO_APPROVAL_SWITCH = false
do
  LOG = {}
  local st, w = state_held(), world()
  st._repo_fail_tick = 1234
  local fired = run_bid(st, w, NOW, LIMIT + 5)
  check("BID TIMEOUT fired", fired ~= nil, fired)
  check("_repo_fail_tick = timeout tick", st._repo_fail_tick == fired, st._repo_fail_tick)
  check("approval #2 still held", st._repo_approved_pid == 2, st._repo_approved_pid)
end

print("7. session case, knob on: held #2 approval, bid #10 -> vote passes")
C.REPO_APPROVAL_SWITCH = true
do
  LOG = {}
  local st, w = state_held(), world()
  local fired = run_bid(st, w, NOW, LIMIT + 5)
  check("no BID TIMEOUT", fired == nil, fired)
  if HAS_PRINT2 then
    check("vote opened for #10", logged("OPEN pill#10"), "")
  end
  -- no allies in the stub: every ballot is in at once, silence = yes
  check("approval now #10", st._repo_approved_pid == 10, st._repo_approved_pid)
  check("no fail cooldown", st._repo_fail_tick == nil, st._repo_fail_tick)
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
