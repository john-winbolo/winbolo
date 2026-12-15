-- =========================================================================
-- test_base_kill_lock.lua -- standalone unit test (2026-12-15) for
-- C.BASE_KILL_FORCE_CAPTURE (base_kill_lock.lua).
--
-- Checks:
--   1. the knob: HELM true, PRESETS.mast and PRESETS.keel false;
--   2. knob on: start arms the lock; it holds on capture_base for that base
--      with 1 shell (the hvm15 g04 case: the shell gate does not matter);
--   3. knob off: start does not arm; an old lock does not hold;
--   4. each end: goal changed (restock turned it back into attack_base),
--      base ours, base restocked (health > 0), base gone, live order;
--   5. each emergency: armour 7 (< IMMINENT_CAPTURE_MIN_ARMOUR 8), and while
--      carrying a pill: shot by a tank, enemy tank in panic range, haul flee
--      hold live; with no pill aboard those three do not end it;
--   6. armour 8 holds (the floor is "<", not "<=").
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_base_kill_lock.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })
_G.BRAIN_DEBUG_MODE = true

local BASES = {}
package.loaded["world"] = {
  base_at = function(_, mx, my) return BASES[mx * 1000 + my] end,
}

local C = require("constants")
local K = require("base_kill_lock")

local fails, checks = 0, 0
local function check(ok, what)
  checks = checks + 1
  if not ok then
    fails = fails + 1
    print("FAIL: " .. what)
  end
end

-- 1. the knob
check(C.BASE_KILL_FORCE_CAPTURE == true, "HELM default BASE_KILL_FORCE_CAPTURE = true")
check(C.PRESETS.mast.BASE_KILL_FORCE_CAPTURE == false, "PRESETS.mast BASE_KILL_FORCE_CAPTURE = false")
check(C.PRESETS.keel.BASE_KILL_FORCE_CAPTURE == false, "PRESETS.keel BASE_KILL_FORCE_CAPTURE = false")

local MX, MY = 140, 137
local function fresh()
  BASES = {}
  BASES[MX * 1000 + MY] = { mx = MX, my = MY, owner = "hostile", health = 0 }
  local state = { tick = 474, goal = { kind = "capture_base", mx = MX, my = MY } }
  local world = {}
  local info = { armour = 40, shells = 1, carried_pills = 0 }
  return state, world, info
end

-- 2. knob on: arms and holds
C.BASE_KILL_FORCE_CAPTURE = true
do
  local s, w, i = fresh()
  K.start(s, MX, MY, 474, i)
  check(s._base_kill_lock ~= nil, "start arms the lock")
  s.tick = 500
  check(K.holds(s, w, i, false) == true, "holds at 1 shell, armour 40")
  check(s._base_kill_lock ~= nil, "lock still set after a hold")
  -- neutral base: capturable at any health
  BASES[MX * 1000 + MY].owner = "neutral"
  BASES[MX * 1000 + MY].health = 3
  check(K.holds(s, w, i, true) == true, "holds on a neutral base")
end

-- 3. knob off
do
  C.BASE_KILL_FORCE_CAPTURE = false
  local s, w, i = fresh()
  K.start(s, MX, MY, 474, i)
  check(s._base_kill_lock == nil, "knob off: start does not arm")
  s._base_kill_lock = { mx = MX, my = MY, start = 474 }
  check(K.holds(s, w, i, true) == false, "knob off: an old lock does not hold")
  check(s._base_kill_lock == nil, "knob off: the old lock is cleared")
  C.BASE_KILL_FORCE_CAPTURE = true
end

-- 4 + 5. each end
-- The why comes from end_reason (no log needed: opt/ strips print2); the
-- END line is checked only where the debug log runs.
local function ends(name, setup, want_rx)
  local s, w, i = fresh()
  K.start(s, MX, MY, 474, i)
  setup(s, w, i)
  local why = K.end_reason(s, w, i, s.tick) or ""
  check(("why=" .. why):find(want_rx) ~= nil, name .. ": why matches " .. want_rx .. " (got: " .. why .. ")")
  local n0 = #LOG
  check(K.holds(s, w, i, true) == false, name .. ": lock ends")
  check(s._base_kill_lock == nil, name .. ": lock cleared")
  if #LOG > n0 then
    local line = LOG[n0 + 1]
    check(line:find("BASE_KILL_LOCK_END", 1, true) and line:find(want_rx) ~= nil,
      name .. ": END line why matches " .. want_rx .. " (got: " .. line .. ")")
  end
end
local function holds(name, setup)
  local s, w, i = fresh()
  K.start(s, MX, MY, 474, i)
  setup(s, w, i)
  check(K.holds(s, w, i, true) == true, name .. ": lock holds")
end

ends("restock turned the goal back", function(s) s.goal.kind = "attack_base" end, "why=goal_changed")
ends("goal on another base", function(s) s.goal.mx = 109 end, "why=goal_changed")
ends("goal none", function(s) s.goal = { kind = "none" } end, "why=goal_changed")
ends("base ours", function() BASES[MX * 1000 + MY].owner = "friendly" end, "why=not_capturable")
ends("base restocked", function() BASES[MX * 1000 + MY].health = 1 end, "why=not_capturable")
ends("base gone", function() BASES = {} end, "why=base_gone")
ends("live order", function(s) s._order = { kind = "goto_tile" } end, "why=order")
ends("armour 7", function(_, _, i) i.armour = 7 end, "why=armour 7<8")
ends("armour 5 (ARMOUR_CRITICAL)", function(_, _, i) i.armour = C.ARMOUR_CRITICAL end, "why=armour")
ends("carrying, shot by a tank", function(s, _, i) i.carried_pills = 1; s._shot_by_tank = true end, "why=carry_shot")
ends("carrying, tank in panic range", function(s, _, i) i.carried_pills = 2; s._prev_panic_tank_in_range = true end,
  "why=carry_panic")
ends("carrying, haul flee hold", function(s, _, i) i.carried_pills = 1; s._haul_flee_hold_until = 600 end,
  "why=haul_flee")
holds("not carrying, shot by a tank", function(s) s._shot_by_tank = true end)
holds("not carrying, tank in panic range", function(s) s._prev_panic_tank_in_range = true end)
holds("carrying, haul flee hold run out", function(s, _, i) i.carried_pills = 1; s._haul_flee_hold_until = 400 end)

-- 6. armour 8 holds
holds("armour 8", function(_, _, i) i.armour = 8 end)

-- the log: one START, HOLD lines carry the base
local starts, holds_n = 0, 0
for _, l in ipairs(LOG) do
  if l:find("BASE_KILL_LOCK_START", 1, true) then starts = starts + 1 end
  if l:find("BASE_KILL_LOCK_HOLD t=500 capture_base (140,137)", 1, true) then holds_n = holds_n + 1 end
end
if #LOG > 0 then
  check(starts >= 1, "START lines logged")
  check(holds_n == 1, "one HOLD line for the non-quiet hold (got " .. holds_n .. ")")
end

print(string.format("test_base_kill_lock: %d/%d checks passed", checks - fails, checks))
if fails > 0 then
  print("FAILED")
  os.exit(1)
end
print("ALL PASS")
