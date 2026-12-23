-- =========================================================================
-- test_angry_stay_stable.lua -- standalone unit test (2026-12-11) for the
-- REFUEL_ANGRY_STAY log (refuel_angry_move.lua M.step).
--
-- refuel_angry_move.find uses reach rule A while the builder is out (leash
-- of his job spot) and rule B while he is in (straight line from the
-- tank). M.step re-runs find on each builder status change, and the STAY
-- log fired on each change of the why, so one unchanged situation flipped
-- ally_claimed <-> no_safe_base on each builder trip (ex10_ally_on: 21
-- lines a game). Checks:
--   1. 6 builder trips, one ally-claimed base 10 tiles away: one STAY line,
--      why=ally_claimed (the more specific reason over both rules);
--   2. the decision is unchanged: no MOVE, no leave, step returns false;
--   3. a new friendly base (the base set changes): one more STAY line;
--   4. the pill calms (not angry) then angers again: one more STAY line.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_angry_stay_stable.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })
_G.BRAIN_DEBUG_MODE = true
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.get_terrain = function() return 7 end

local JOB = nil
package.loaded["goals"] = {
  refuel_carry_job_spot = function() return JOB and JOB[1], JOB and JOB[2] end,
  refuel_pad_blocked = function() return false end,
  refuel_pad_safe = function() return true end,
}
local CLAIM = "1"     -- the ally broadcasts refuel_at_base on base 1
package.loaded["ally_state"] = {
  iter_active = function()
    local done = false
    return function()
      if done then return nil end
      done = true
      return 1, { last_tick = 4990, info = { goal = "refuel_at_base", target = CLAIM } }
    end
  end,
}
package.loaded["cpathfinder"] = { KIND_NORMAL = 0, smart_cost = function() return 28 end,
  estimate_tank_travel_ticks = function() return 28 end }
local IV = 47
package.loaded["base_shield_v2"] = {
  interval = function() return IV end,
  leave_hold = function() return false end, leave_hold_reset = function() end,
  base_armour = function() return 1 end,
}

local C = require("constants")
-- These checks test the old debug path (the side-by-side v2 run, keep_all,
-- v1 first, the tank-reach STAY log): BRAIN_DEBUG_NO_FEEDBACK off.
C.BRAIN_DEBUG_NO_FEEDBACK = false
local RAM = require("refuel_angry_move")
C.REFUEL_ANGRY_PILL_MOVE = true

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end
local function count(pat)
  local n = 0
  for _, s in ipairs(LOG) do if s:find(pat) then n = n + 1 end end
  return n
end
local function wu(m) return m * 256 + 128 end

local PAD, PILL, Q = { 102, 131 }, { 101, 132 }, { 102, 121 }
local world = { bases = { [0] = { mx = PAD[1], my = PAD[2], owner = "friendly" },
                          [1] = { mx = Q[1], my = Q[2], owner = "friendly" } } }
local state = {}
local S = { bmx = PAD[1], bmy = PAD[2], pill = { mx = PILL[1], my = PILL[2] }, v2 = { f1 = 1000 } }
local x = { pill_attack_ticks = 100 }
local now = 5000
local any_hold = false
local function trips(n)
  for _ = 1, n do
    for _, out in ipairs({ true, false }) do
      JOB = out and { 101, 131 } or nil          -- builder out: job = the wall square
      local info = { player_number = 0, tankx = wu(PAD[1]), tanky = wu(PAD[2]), armour = 20, shells = 20,
                     trees = 5, man_status = out and C.LGM_MOVING or C.LGM_INTANK }
      for _ = 1, 20 do
        now = now + 1
        if RAM.step(state, world, info, S, now, x) then any_hold = true end
      end
    end
  end
end

print("1-2. 6 builder trips, one ally-claimed base")
trips(6)
for _, s in ipairs(LOG) do print("    log: " .. s) end
if HAS_PRINT2 then
  check("1: one STAY line", count("REFUEL_ANGRY_STAY") == 1, count("REFUEL_ANGRY_STAY"))
  check("1: why=ally_claimed", count("REFUEL_ANGRY_STAY.*why=ally_claimed") == 1, LOG[1])
end
check("2: no MOVE", count("REFUEL_ANGRY_MOVE") == 0)
check("2: never holds the loop", not any_hold)
check("2: no pin", state._refuel_angry == nil)

print("3. a new friendly base far away: one more STAY line")
world.bases[2] = { mx = 160, my = 160, owner = "friendly" }
trips(3)
if HAS_PRINT2 then
  check("3: two STAY lines", count("REFUEL_ANGRY_STAY") == 2, count("REFUEL_ANGRY_STAY"))
end
world.bases[2] = nil

print("4. calm, then angry again: one more STAY line")
IV = 120; trips(1); IV = 47; trips(3)
if HAS_PRINT2 then
  check("4: three STAY lines", count("REFUEL_ANGRY_STAY") == 3, count("REFUEL_ANGRY_STAY"))
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
