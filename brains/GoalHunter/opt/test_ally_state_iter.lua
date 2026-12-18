-- =========================================================================
-- test_ally_state_iter.lua — standalone unit tests for ally_state.iter_active
--
-- iter_active is read by about 60 `for pn, slot in ally_state.iter_active(...)`
-- loops across the brain, several of them nested. It hands the generic `for`
-- a shared function plus one number, so a call allocates nothing. These tests
-- pin what every caller relies on:
--   * only active slots are yielded, in rising player number order
--   * max_age == nil yields every active slot, whatever its age
--   * a number yields a slot only while (now - last_tick) <= max_age
--   * no active slot yields nothing
--   * a nested loop does not disturb the outer loop
--   * a cleared slot is no longer yielded
--   * the same answers as a plain scan of the slots, on random slot states
--   * a loop allocates nothing
-- No engine: allies are fed straight into ally_state.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit test_ally_state_iter.lua
-- or with any lua on PATH.
-- =========================================================================

package.path = "./?.lua;" .. package.path

local AS = require("ally_state")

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

-- The player numbers a loop yields, as "a,b,c". Also checks each slot is the
-- slot of that player number.
local function yielded(now, max_age)
  local out, slots_ok = {}, true
  for pn, slot in AS.iter_active(now, max_age) do
    out[#out + 1] = pn
    if slot ~= AS.slots[pn] then slots_ok = false end
  end
  return table.concat(out, ","), slots_ok
end

-- A plain scan of the slots; the reference for the random cases.
local function reference(now, max_age)
  local out = {}
  for pn = 0, AS.MAX_TANKS - 1 do
    local slot = AS.slots[pn]
    if slot ~= nil and slot.active then
      if max_age == nil or (now - slot.last_tick) <= max_age then out[#out + 1] = pn end
    end
  end
  return table.concat(out, ",")
end

print("no active slot")
AS.init()
check("yields nothing with an age", yielded(100, 50) == "", yielded(100, 50))
check("yields nothing with no age", yielded(100, nil) == "", yielded(100, nil))

print("order and the age limit")
AS.init()
AS.set_info(9, 100, { goal = "a" })
AS.set_info(2, 400, { goal = "b" })
AS.set_info(15, 500, { goal = "c" })
AS.set_info(0, 450, { goal = "d" })
do
  local got, slots_ok = yielded(500, nil)
  check("no age: every active slot, rising order", got == "0,2,9,15", got)
  check("each slot is that player's slot", slots_ok, slots_ok)
end
check("age 100: last heard at 400 or later", yielded(500, 100) == "0,2,15", yielded(500, 100))
check("age 99: the slot exactly 100 old is dropped", yielded(500, 99) == "0,15", yielded(500, 99))
check("age 0: only a slot heard this tick", yielded(500, 0) == "15", yielded(500, 0))
check("age 400: the oldest slot is exactly on the limit", yielded(500, 400) == "0,2,9,15", yielded(500, 400))

print("nested loops")
do
  local outer, pairs_seen = {}, 0
  for pn in AS.iter_active(500, nil) do
    outer[#outer + 1] = pn
    for _ in AS.iter_active(500, 100) do pairs_seen = pairs_seen + 1 end
  end
  check("outer loop is not disturbed", table.concat(outer, ",") == "0,2,9,15", table.concat(outer, ","))
  check("inner loop runs in full each time", pairs_seen == 12, pairs_seen)
end

print("a cleared slot")
AS.clear(2)
check("is no longer yielded", yielded(500, nil) == "0,9,15", yielded(500, nil))
AS.clear(0); AS.clear(9); AS.clear(15)
check("all cleared yields nothing", yielded(500, nil) == "", yielded(500, nil))

print("random slot states against a plain scan")
do
  math.randomseed(7)
  local cases, differ, first = 0, 0, nil
  for _ = 1, 500 do
    for pn = 0, AS.MAX_TANKS - 1 do AS.clear(pn) end
    local now = math.random(0, 5000)
    for pn = 0, AS.MAX_TANKS - 1 do
      if math.random() < 0.5 then AS.set_info(pn, math.random(0, now), { goal = "x" }) end
    end
    for _, age in ipairs({ false, 0, 1, 100, 1750, 100000 }) do
      local max_age = age or nil
      local got, want = yielded(now, max_age), reference(now, max_age)
      cases = cases + 1
      if got ~= want then
        differ = differ + 1
        first = first or string.format("now=%d age=%s got=%s want=%s", now, tostring(max_age), got, want)
      end
    end
  end
  check(string.format("%d cases match", cases), differ == 0, first)
end

print("allocation")
do
  AS.init()
  for pn = 0, 7 do AS.set_info(pn, 3000, { goal = "x" }) end
  local n = 0
  collectgarbage("collect")
  collectgarbage("stop")
  local before = collectgarbage("count")
  for _ = 1, 10000 do
    for pn in AS.iter_active(3000, 1750) do n = n + pn end
    for pn in AS.iter_active(3000, nil) do n = n + pn end
  end
  local kb = collectgarbage("count") - before
  collectgarbage("restart")
  -- An iterator that allocates a closure on every call uses over 4000 KB
  -- here. A few KB of slack covers
  -- what the VM itself allocates while the loop runs.
  check("20000 loops allocate under 16 KB", kb < 16, string.format("%.1f KB", kb))
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
