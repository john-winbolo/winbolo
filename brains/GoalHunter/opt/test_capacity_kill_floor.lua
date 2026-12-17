-- =========================================================================
-- test_capacity_kill_floor.lua — standalone unit tests (2026-11-30) for
-- CAPACITY_KILL_CUT_FLOOR, the floor under a kill-streak tier cut.
-- The tier rule lives inline in Brain.think (init.lua), so this test cuts
-- that block (from after "so they test the real code." to "End of the tier
-- rule") out of init.lua and runs it as a function: it tests the real code.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_capacity_kill_floor.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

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

local f = assert(io.open("init.lua", "rb"))
local src = f:read("*a")
f:close()
local a0 = src:find("    -- this file and run it, so they test the real code.", 1, true)
local a = a0 and src:find("\n", a0, true) + 1
local b = src:find("    -- End of the tier rule.", 1, true)
assert(a and b and b > a, "tier block not found in init.lua")
local chunk = "return function(state, C, killed, prev_tier, tgt_ms, last_ms, host_tier, pin)\n"
  .. src:sub(a, b - 1) .. "\n  return cur\nend"
local tier_step = assert((loadstring or load)(chunk, "init_tier_block"))()

local function consts(floor)
  return {
    CAPACITY_KILL_STREAK_N = 2, CAPACITY_KILL_STREAK_WINDOW = 100,
    CAPACITY_KILLED_CUT = 1, CAPACITY_KILLED_AVOID = 50,
    CAPACITY_DROP_BIG_RATIO = 1.5, CAPACITY_DROP_RATIO = 1.2,
    CAPACITY_RAISE_FREE_RATIO = 0.4, CAPACITY_RAISE_RATIO = 0.7,
    CAPACITY_RAISE_HEADROOM = 0.9, CAPACITY_KILL_CUT_FLOOR = floor,
  }
end

-- Two kills two ticks apart (the 2nd is a streak kill) starting at `tier`.
local function streak(C, tier)
  local st = { tick = 100, _tier_killed = {}, _capacity_ratio_ewma = 1.0 }
  local t1 = tier_step(st, C, true, tier, 10, 15)
  st.tick = 102
  local t2 = tier_step(st, C, true, t1, 10, 15)
  return t1, t2, st
end

print("floor 9 (default)")
do
  local C = consts(9)
  local t1, t2, st = streak(C, 10)
  check("first kill holds tier 10", t1 == 10, t1)
  check("streak kill 10 -> 9", t2 == 9, t2)
  check("tier 10 marked killed", st._tier_killed[10] == 102, st._tier_killed[10])
  local _, t3, st3 = streak(C, 9)
  check("streak kill at 9 stays 9", t3 == 9, t3)
  check("tier 9 not marked killed", st3._tier_killed[9] == nil, st3._tier_killed[9])
  local _, t4, st4 = streak(C, 7)
  check("streak kill below floor (7) holds 7, never raised", t4 == 7, t4)
  check("tier 7 not marked killed", st4._tier_killed[7] == nil, st4._tier_killed[7])
  C.CAPACITY_KILLED_CUT = 3
  local _, t5 = streak(C, 10)
  check("cut 3 from 10 stops at 9", t5 == 9, t5)
  -- the ratio rule can still go below the floor
  local st6 = { tick = 50, _tier_killed = {}, _capacity_ratio_ewma = 1.6 }
  local t6 = tier_step(st6, C, false, 9, 10, 16)
  check("ratio > 1.5 still drops 9 -> 7", t6 == 7, t6)
end

print("floor 0 (off, MAST)")
do
  local C = consts(0)
  local _, t2, st = streak(C, 10)
  check("streak kill 10 -> 9", t2 == 9, t2)
  local _, t3, st3 = streak(C, 9)
  check("streak kill 9 -> 8", t3 == 8, t3)
  check("tier 9 marked killed", st3._tier_killed[9] == 102, st3._tier_killed[9])
  local _, t4 = streak(C, 1)
  check("streak kill at 1 stays 1", t4 == 1, t4)
  C.CAPACITY_KILLED_CUT = 3
  local _, t5 = streak(C, 10)
  check("cut 3 from 10 -> 7", t5 == 7, t5)
end

print("constants")
do
  local K = require("constants")
  check("default floor 9", K.CAPACITY_KILL_CUT_FLOOR == 9, K.CAPACITY_KILL_CUT_FLOOR)
  check("MAST floor 0", K.PRESETS.mast.CAPACITY_KILL_CUT_FLOOR == 0, K.PRESETS.mast.CAPACITY_KILL_CUT_FLOOR)
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
