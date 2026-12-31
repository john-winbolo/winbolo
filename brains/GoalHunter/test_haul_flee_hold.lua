-- =========================================================================
-- test_haul_flee_hold.lua -- standalone unit tests (2026-12-07) for
-- C.HAUL_FLEE_HOLD_TICKS (goals.lua M.haul_flee_hold, the CRITICAL flee
-- injection in goal_selection). Debug session g05 bot1 t=116832..116997:
-- 1 pill aboard, builder in tank; a pill shell injected flee_to_base; at the
-- timer replan 116897 no shell was in flight, no flee row was injected and
-- capture_base beside an enemy pill won.
--   1. knobs: 150 by default, 0 in KEEL and MAST.
--   2. a trigger at t stamps the hold and the flee is injected.
--   3. t+1 .. t+149 with no trigger: the flee is still injected (hold),
--      the stamp does not move, ticks left count down.
--   4. t+150: no flee, the stamp clears.
--   5. a new trigger during the hold re-stamps from that tick.
--   6. carry 0 (level 0 or no carried pills) clears the hold.
--   7. knob 0: the old rule, no flee once the trigger is false.
--   8. pretend carry and "KILL ME": no hold tick (stamp kept).
--   9. h.triggered is not changed (take_cover reads it).
--  10. HAUL_FLEE_HOLD log lines are edge-triggered.
--  11. goals.lua: the injection calls the hold; the desc shows hold(N left);
--      take_cover does not read the hold.
--  12. C_NAMES.
-- No engine: M.haul_flee_hold is driven with hand-made haul tables.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_haul_flee_hold.lua
-- =========================================================================

local SRC
for _, a in ipairs(arg or {}) do
  local v = a:match("^src=(.+)$")
  if v then SRC = v end
end
package.path = (SRC and (SRC .. "/?.lua;") or "") .. "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

if math.atan2 then
  local _a1, _a2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _a1(y) else return _a2(y, x) end end
end
local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end }, { __call = function(_, s) LOG[#LOG + 1] = s end })
_G.print2 = function(s) LOG[#LOG + 1] = s end
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 1
_G.OBJECT_NEUTRAL = _G.OBJECT_NEUTRAL or 4

local C = require("constants")
local G = require("goals")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

local HOLD = G.haul_flee_hold
local T0 = 116832
-- The goal_selection branch: base answer, then the hold.
local function inject(st, h, km)
  local d = false
  if h.level > 0 and not h.pretend then
    d = (h.triggered or false) and not km
  end
  return HOLD(st, { carried_pills = h.carry or 1 }, h, d, km)
end
local function shell() return { level = 0.25, split_only = true, carry = 1, triggered = true, split_shell = "no_blocker" } end
local function quiet() return { level = 0.25, split_only = true, carry = 1, triggered = false } end

-- ── 1. knobs ─────────────────────────────────────────────────────────────
print("1. knobs")
do
  local D = dofile((SRC and (SRC .. "/") or "") .. "constants.lua")
  check("HAUL_FLEE_HOLD_TICKS default 150", D.HAUL_FLEE_HOLD_TICKS == 150, D.HAUL_FLEE_HOLD_TICKS)
  check("keel 0", D.PRESETS.keel.HAUL_FLEE_HOLD_TICKS == 0, D.PRESETS.keel.HAUL_FLEE_HOLD_TICKS)
  check("mast 0", D.PRESETS.mast.HAUL_FLEE_HOLD_TICKS == 0, D.PRESETS.mast.HAUL_FLEE_HOLD_TICKS)
end
C.HAUL_FLEE_HOLD_TICKS = 150

-- ── 2-4. trigger, hold, expiry ──────────────────────────────────────────
print("2. trigger stamps the hold")
local st = { tick = T0 }
check("trigger tick injects flee", inject(st, shell()) == true)
check("stamp = t + 150", st._haul_flee_hold_until == T0 + 150, st._haul_flee_hold_until)
check("not a hold tick (no left)", st._haul_flee_hold_left == nil, st._haul_flee_hold_left)

print("3. t+1 .. t+149 with no trigger")
do
  local all, stamp_ok, left_ok = true, true, true
  for dt = 1, 149 do
    st.tick = T0 + dt
    if inject(st, quiet()) ~= true then all = false end
    if st._haul_flee_hold_until ~= T0 + 150 then stamp_ok = false end
    if st._haul_flee_hold_left ~= 150 - dt then left_ok = false end
  end
  check("flee injected on all 149 ticks", all)
  check("stamp never moves (no self-extension)", stamp_ok)
  check("left counts down 149 .. 1", left_ok)
  st.tick = T0 + 65   -- the g05 timer replan 116897
  check("g05 replan t=116897 injects flee", inject(st, quiet()) == true)
  check("  ... 85 left", st._haul_flee_hold_left == 85, st._haul_flee_hold_left)
end

print("4. t+150: the hold ends")
st.tick = T0 + 150
check("no flee at t+150", inject(st, quiet()) == false)
check("stamp cleared", st._haul_flee_hold_until == nil, st._haul_flee_hold_until)
check("no left", st._haul_flee_hold_left == nil)
st.tick = T0 + 151
check("no flee at t+151", inject(st, quiet()) == false)

-- ── 5. re-trigger ───────────────────────────────────────────────────────
print("5. new trigger during the hold re-stamps")
do
  local s = { tick = 1000 }
  inject(s, shell())
  s.tick = 1100; inject(s, quiet())
  check("hold at 1100", s._haul_flee_hold_left == 50, s._haul_flee_hold_left)
  s.tick = 1120; inject(s, shell())
  check("re-stamp = 1120 + 150", s._haul_flee_hold_until == 1270, s._haul_flee_hold_until)
  s.tick = 1260
  check("still held at 1260", inject(s, quiet()) == true and s._haul_flee_hold_left == 10)
end

-- ── 6. carry 0 clears ───────────────────────────────────────────────────
print("6. carry 0 clears the hold")
do
  local s = { tick = 2000 }
  inject(s, shell())
  s.tick = 2010
  local h = { level = 0, carry = 0, triggered = false }
  check("level 0: no flee", inject(s, h) == false)
  check("level 0: stamp cleared", s._haul_flee_hold_until == nil)
  s.tick = 2020
  check("carry back to 1, no trigger: no flee", inject(s, quiet()) == false)

  local s2 = { tick = 3000 }
  inject(s2, shell())
  s2.tick = 3010
  local h2 = { level = 0.25, split_only = true, carry = 0, triggered = false }
  check("carried_pills 0: no flee", inject(s2, h2) == false)
  check("carried_pills 0: stamp cleared", s2._haul_flee_hold_until == nil)
end

-- ── 7. knob 0 ───────────────────────────────────────────────────────────
print("7. knob 0 = old rule")
do
  C.HAUL_FLEE_HOLD_TICKS = 0
  local s = { tick = 4000 }
  check("trigger still injects", inject(s, shell()) == true)
  check("no stamp", s._haul_flee_hold_until == nil)
  s.tick = 4001
  check("no trigger: no flee", inject(s, quiet()) == false)
  -- knob turned off mid-hold clears the stamp
  C.HAUL_FLEE_HOLD_TICKS = 150
  local s2 = { tick = 5000 }
  inject(s2, shell())
  C.HAUL_FLEE_HOLD_TICKS = 0
  s2.tick = 5001
  check("knob off mid-hold: no flee", inject(s2, quiet()) == false)
  check("knob off mid-hold: stamp cleared", s2._haul_flee_hold_until == nil)
  C.HAUL_FLEE_HOLD_TICKS = false
  local s3 = { tick = 5100 }
  inject(s3, shell()); s3.tick = 5101
  check("knob false: no flee", inject(s3, quiet()) == false)
  C.HAUL_FLEE_HOLD_TICKS = 150
end

-- ── 8. pretend / KILL ME ────────────────────────────────────────────────
print("8. pretend carry and KILL ME")
do
  local s = { tick = 6000 }
  inject(s, shell())
  s.tick = 6010
  local hp = { level = 0.25, carry = 1, pretend = true, triggered = false }
  check("pretend: no flee", inject(s, hp) == false)
  check("pretend: stamp kept", s._haul_flee_hold_until == 6150)
  s.tick = 6020
  check("KILL ME: no flee", inject(s, quiet(), true) == false)
  s.tick = 6030
  check("after KILL ME: hold again", inject(s, quiet()) == true)
  check("KILL ME trigger tick: no flee, no stamp change",
        (function() local s2 = { tick = 7000 }; local r = inject(s2, shell(), true)
                    return r == false and s2._haul_flee_hold_until == nil end)())
end

-- ── 9. h.triggered unchanged ────────────────────────────────────────────
print("9. h.triggered is not changed")
do
  local s = { tick = 8000 }
  inject(s, shell())
  s.tick = 8001
  local h = quiet()
  inject(s, h)
  check("hold tick leaves h.triggered false", h.triggered == false, h.triggered)
end

-- ── 10. log ─────────────────────────────────────────────────────────────
print("10. HAUL_FLEE_HOLD log")
do
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local s = { tick = 9000 }
  inject(s, shell())
  s.tick = 9001; inject(s, shell())
  for dt = 2, 160 do s.tick = 9000 + dt; inject(s, quiet()) end
  local n = 0
  for i = 1, #LOG do if LOG[i]:find("^HAUL_FLEE_HOLD") then n = n + 1 end end
  if HAS_PRINT2 then
    check("3 lines (start, hold, end)", n == 3, n)
    check("start line", LOG[1] and LOG[1]:find("^HAUL_FLEE_HOLD t=9000 state=start left=150 why=no_blocker") ~= nil, LOG[1])
    check("hold line", LOG[2] and LOG[2]:find("^HAUL_FLEE_HOLD t=9002 state=hold left=149 why=no_trigger") ~= nil, LOG[2])
    check("end line", LOG[3] and LOG[3]:find("^HAUL_FLEE_HOLD t=9151 state=end left=0 why=expired") ~= nil, LOG[3])
  end
end

-- ── 11. goals.lua source ────────────────────────────────────────────────
print("11. goals.lua")
do
  local f = io.open((SRC and (SRC .. "/") or "") .. "goals.lua", "r")
  local s = f:read("*a"); f:close()
  check("injection calls the hold",
        s:find("_do_flee = M.haul_flee_hold(state, info, _haul, _do_flee, _km_exec)", 1, true) ~= nil)
  check("desc shows hold(N left)", s:find('" hold(%d left)", state._haul_flee_hold_left', 1, true) ~= nil)
  local n = 0
  for _ in s:gmatch("haul_flee_hold%(") do n = n + 1 end
  check("one caller (+ definition)", n == 2, n)
  local tc = s:match("local function eval_take_cover.-\nend\n")
  check("take_cover does not read the hold", tc ~= nil and tc:find("haul_flee_hold") == nil)
end

-- ── 12. C_NAMES ─────────────────────────────────────────────────────────
print("12. C_NAMES")
do
  local f = io.open((SRC and (SRC .. "/") or "") .. "pool_render.lua", "r")
  local s = f:read("*a"); f:close()
  check("HAUL_FLEE_HOLD_TICKS in C_NAMES", s:find('"HAUL_FLEE_HOLD_TICKS"', 1, true) ~= nil)
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
