-- =========================================================================
-- test_capacity_host_tier.lua — standalone unit tests (2026-12-01) for the
-- tier rule in Brain.think: the host tier (CAPACITY_HOST_TIER) and its
-- per-bot kill-streak step, the per-bot anti-bounce holds
-- (CAPACITY_RAISE_HOLD_S, CAPACITY_DROP_HOLD_S), the cheaper-only drop
-- (CAPACITY_DROP_CHEAPER_ONLY) and a pinned tier.
-- The tier rule lives inline in Brain.think (init.lua), so this test cuts
-- that block (from after "so they test the real code." to "End of the tier
-- rule") out of init.lua and runs it as a function: it tests the real code.
-- The host tier's own hold (drop 1 step per second, raise after 10 s) is in
-- C (bot_manager.c botHostTierStep) and has its own C unit test.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_capacity_host_tier.lua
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

-- Today's defaults (holds 5 s / 2 s, cheaper only, floor 9, streak 2 in 100).
local function consts(over)
  local c = {
    CAPACITY_KILL_STREAK_N = 2, CAPACITY_KILL_STREAK_WINDOW = 100,
    CAPACITY_KILLED_CUT = 1, CAPACITY_KILLED_AVOID = 50,
    CAPACITY_DROP_BIG_RATIO = 1.5, CAPACITY_DROP_RATIO = 1.2,
    CAPACITY_RAISE_FREE_RATIO = 0.4, CAPACITY_RAISE_RATIO = 0.7,
    CAPACITY_RAISE_HEADROOM = 0.9, CAPACITY_KILL_CUT_FLOOR = 9,
    CAPACITY_RAISE_HOLD_S = 5, CAPACITY_DROP_HOLD_S = 2,
    CAPACITY_DROP_CHEAPER_ONLY = true, CAPACITY_DROP_CHEAPER_MIN = 0.05,
  }
  for k, v in pairs(over or {}) do c[k] = v end
  return c
end
local function st(tick, ratio, ms)
  return { tick = tick, _tier_killed = {}, _capacity_ratio_ewma = ratio, _tier_ms = ms or {} }
end

print("host tier")
do
  local C = consts()
  local s = st(100, 1.0)
  check("no kill: the host tier", tier_step(s, C, false, 10, 10, 10, 7) == 7)
  check("high ratio does not move it", tier_step(st(100, 3.0), C, false, 7, 10, 30, 7) == 7)
  check("low ratio does not move it", tier_step(st(100, 0.1), C, false, 7, 10, 1, 7) == 7)
  -- kill streak: first kill holds the host tier, second goes 1 under
  C.CAPACITY_KILL_CUT_FLOOR = 0
  s = st(100, 1.0)
  local t1 = tier_step(s, C, true, 7, 10, 15, 7)
  s.tick = 102
  local t2 = tier_step(s, C, true, t1, 10, 15, 7)
  check("first kill holds 7", t1 == 7, t1)
  check("streak kill: 1 under the host tier (6)", t2 == 6, t2)
  -- more kills, a big cut: never more than 1 under
  C.CAPACITY_KILLED_CUT = 3
  local t = t2
  for i = 1, 10 do s.tick = 102 + i; t = tier_step(s, C, true, t, 10, 30, 7) end
  check("10 more streak kills, cut 3: still 6", t == 6, t)
  s._capacity_ratio_ewma = 5.0
  s.tick = 150
  t = tier_step(s, C, false, t, 10, 50, 7)
  check("inside the window, ratio 5: still 6", t == 6, t)
  s.tick = 112 + 100
  t = tier_step(s, C, false, t, 10, 10, 7)
  check("window passed: back to the host tier 7", t == 7, t)
  -- the host tier moves while the streak runs: follows it, 1 under
  s.tick = 300; tier_step(s, C, true, 7, 10, 15, 7)
  s.tick = 301; t = tier_step(s, C, true, 7, 10, 15, 7)
  s.tick = 320; t = tier_step(s, C, false, t, 10, 10, 5)
  check("host tier drops to 5 in the streak: 4", t == 4, t)
end

print("host tier, kill floor 9")
do
  local C = consts()
  local s = st(100, 1.0)
  tier_step(s, C, true, 10, 10, 15, 10); s.tick = 101
  check("host 10, streak: 9", tier_step(s, C, true, 10, 10, 15, 10) == 9)
  s = st(100, 1.0)
  tier_step(s, C, true, 9, 10, 15, 9); s.tick = 101
  check("host 9, streak: stays 9 (floor)", tier_step(s, C, true, 9, 10, 15, 9) == 9)
  s = st(100, 1.0)
  tier_step(s, C, true, 6, 10, 15, 6); s.tick = 101
  check("host 6 (under the floor), streak: stays 6", tier_step(s, C, true, 6, 10, 15, 6) == 6)
end

print("host tier, cheaper-only step")
do
  local C = consts({ CAPACITY_KILL_CUT_FLOOR = 0 })
  local s = st(100, 1.0, { [7] = 10, [6] = 9.8 })
  tier_step(s, C, true, 7, 10, 15, 7); s.tick = 101
  check("tier 6 not cheaper: stays 7", tier_step(s, C, true, 7, 10, 15, 7) == 7)
  s = st(100, 1.0, { [7] = 10, [6] = 8 })
  tier_step(s, C, true, 7, 10, 15, 7); s.tick = 101
  check("tier 6 cheaper: 6", tier_step(s, C, true, 7, 10, 15, 7) == 6)
  s = st(100, 1.0, { [7] = 10 })
  tier_step(s, C, true, 7, 10, 15, 7); s.tick = 101
  check("tier 6 no history: 6", tier_step(s, C, true, 7, 10, 15, 7) == 6)
end

print("per-bot cheaper-only drop")
do
  local C = consts()
  check("ratio 1.3, tier 9 not cheaper: stays 10",
    tier_step(st(100, 1.3, { [10] = 10, [9] = 9.9 }), C, false, 10, 10, 13) == 10)
  check("ratio 1.3, tier 9 cheaper: 9",
    tier_step(st(100, 1.3, { [10] = 10, [9] = 8 }), C, false, 10, 10, 13) == 9)
  check("ratio 1.3, tier 9 no history: 9",
    tier_step(st(100, 1.3, { [10] = 10 }), C, false, 10, 10, 13) == 9)
  check("ratio 1.6, 8 not cheaper, 9 cheaper: 9",
    tier_step(st(100, 1.6, { [10] = 10, [9] = 8, [8] = 10 }), C, false, 10, 10, 16) == 9)
  check("ratio 1.6, 8 cheaper: 8",
    tier_step(st(100, 1.6, { [10] = 10, [9] = 8, [8] = 7 }), C, false, 10, 10, 16) == 8)
  C.CAPACITY_DROP_CHEAPER_ONLY = false
  check("cheaper-only off: ratio 1.3 drops to 9",
    tier_step(st(100, 1.3, { [10] = 10, [9] = 10 }), C, false, 10, 10, 13) == 9)
end

print("per-bot holds")
do
  local C = consts({ CAPACITY_DROP_CHEAPER_ONLY = false })
  local s = st(1000, 1.3)
  local t = tier_step(s, C, false, 10, 10, 13)
  check("drop 10 -> 9", t == 9, t)
  s._capacity_ratio_ewma = 0.1
  s.tick = 1000 + 249
  t = tier_step(s, C, false, t, 10, 1)
  check("4.98 s after the drop: no raise", t == 9, t)
  s.tick = 1000 + 250
  t = tier_step(s, C, false, t, 10, 1)
  check("5 s after the drop: raise to 10", t == 10, t)
  s._capacity_ratio_ewma = 1.3
  s.tick = 1250 + 99
  t = tier_step(s, C, false, t, 10, 13)
  check("1.98 s after the raise: no ratio drop", t == 10, t)
  -- a kill streak still cuts inside the drop hold
  s.tick = 1250 + 50; tier_step(s, C, true, 10, 10, 15)
  s.tick = 1250 + 51
  t = tier_step(s, C, true, 10, 10, 15)
  check("kill streak inside the drop hold: 10 -> 9", t == 9, t)
  s = st(1000, 1.3); s._capacity_raise_tick = 1000 - 100
  t = tier_step(s, C, false, 10, 10, 13)
  check("2 s after the raise: ratio drop", t == 9, t)
end

print("MAST (holds 0, cheaper off): bounces as in 2.2.1")
do
  local C = consts({ CAPACITY_RAISE_HOLD_S = 0, CAPACITY_DROP_HOLD_S = 0,
                     CAPACITY_DROP_CHEAPER_ONLY = false, CAPACITY_KILL_CUT_FLOOR = 0,
                     CAPACITY_KILL_STREAK_N = 1, CAPACITY_KILLED_CUT = 3 })
  local s = st(1000, 1.6, { [10] = 10, [9] = 10, [8] = 10 })
  local t = tier_step(s, C, false, 10, 10, 16)
  check("ratio 1.6: 10 -> 8", t == 8, t)
  s._capacity_ratio_ewma = 0.1; s.tick = 1001
  t = tier_step(s, C, false, t, 10, 1)
  check("next think, ratio 0.1: 8 -> 9", t == 9, t)
  s._capacity_ratio_ewma = 1.3; s.tick = 1002
  t = tier_step(s, C, false, t, 10, 13)
  check("next think, ratio 1.3: 9 -> 8", t == 8, t)
  s.tick = 1003
  t = tier_step(s, C, true, t, 10, 15)
  check("one kill cuts 3: 8 -> 5", t == 5, t)
end

print("pinned tier")
do
  for _, ht in ipairs({ false, true }) do
    local C = consts({ CAPACITY_KILL_CUT_FLOOR = 0, CAPACITY_KILLED_CUT = 3,
                       CAPACITY_DROP_CHEAPER_ONLY = false })
    local host = ht and 10 or nil
    local s = st(100, 3.0)
    local t = 6
    local moved = false
    for i = 1, 300 do
      s.tick = 100 + i
      local kill = (i % 2) == 0
      s._capacity_ratio_ewma = (i < 150) and 3.0 or 0.05
      t = tier_step(s, C, kill, t, 10, kill and 15 or 30, host, 6)
      if t ~= 6 then moved = true end
    end
    local tag = ht and "host tier on" or "host tier off"
    check("pin 6, " .. tag .. ": kill streaks + ratio 3 then 0.05 for 300 thinks: stays 6",
      not moved and t == 6, t)
    check("pin 6, " .. tag .. ": no tier marked killed", next(s._tier_killed) == nil)
  end
  local C = consts()
  check("pin 10 with host tier 3: 10", tier_step(st(100, 1.0), C, false, 10, 10, 10, 3, 10) == 10)
end

print("constants")
do
  local K = require("constants")
  check("CAPACITY_HOST_TIER default true", K.CAPACITY_HOST_TIER == true)
  check("CAPACITY_HOST_DROP_HOLD_S 1", K.CAPACITY_HOST_DROP_HOLD_S == 1)
  check("CAPACITY_HOST_RAISE_HOLD_S 10", K.CAPACITY_HOST_RAISE_HOLD_S == 10)
  check("CAPACITY_RAISE_HOLD_S 5", K.CAPACITY_RAISE_HOLD_S == 5)
  check("CAPACITY_DROP_HOLD_S 2", K.CAPACITY_DROP_HOLD_S == 2)
  check("CAPACITY_DROP_CHEAPER_ONLY true", K.CAPACITY_DROP_CHEAPER_ONLY == true)
  local M = K.PRESETS.mast
  check("MAST CAPACITY_HOST_TIER false", M.CAPACITY_HOST_TIER == false)
  check("MAST CAPACITY_RAISE_HOLD_S 0", M.CAPACITY_RAISE_HOLD_S == 0)
  check("MAST CAPACITY_DROP_HOLD_S 0", M.CAPACITY_DROP_HOLD_S == 0)
  check("MAST CAPACITY_DROP_CHEAPER_ONLY false", M.CAPACITY_DROP_CHEAPER_ONLY == false)
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
