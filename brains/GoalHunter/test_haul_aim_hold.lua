-- =========================================================================
-- test_haul_aim_hold.lua -- standalone unit tests (2026-12-05) for
-- C.HAUL_SPLIT_AIM_HOLD_EARLIER (Andrew, 2026-12-05): attack_pill `aim` is an
-- EARLIER step (goals.haul_split_earlier) while attack.lua's aim block holds
-- on the anger cool-down gate or quick_repair.first_hold (goal._aim_hold,
-- goal._aim_hold_tick). A stale mark (> 2 ticks) does not count.
-- Case: 20261205_025622_1_helm_vs_mast_bcb bot1 t=8909..9574.
-- No engine: a hand-made grass map, stubbed threat grid.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_haul_aim_hold.lua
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
package.loaded["print2"] = setmetatable({ set_tick = function() end },
  { __call = function(_, s) LOG[#LOG + 1] = s end })
_G.print2 = function(s) LOG[#LOG + 1] = s end
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 1
_G.OBJECT_NEUTRAL = _G.OBJECT_NEUTRAL or 4

local C      = require("constants")
local U      = require("util")
local threat = require("threat")
local G      = require("goals")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

-- ── Map and stubs ────────────────────────────────────────────────────────
U.ttype = function() return C.T_GRASS end
U.ttype_peek = U.ttype
local PILL_AT = 0
threat.pill_at = function() return PILL_AT end
C.HAUL_SHELL_SPLIT = true
C.HAUL_ONE_PILL_BRAVE = true
C.PT2_HAUL_KEEP_TAKE = true

local TX, TY = 100 * 256 + 128, 100 * 256 + 128   -- the tank, square centre
-- Pill #4 (target) 5 squares north, pill #1 (other) 5 squares west.
local function world()
  return { pills = {
    [4] = { mx = 100, my = 95, owner = "hostile", health = 15 },
    [1] = { mx = 95, my = 100, owner = "hostile", health = 15 },
  } }
end
-- A pill shell 2 squares north flying south (from pill #4).
local function shell_target()
  return { type = OBJECT_SHOT, info = OBJECT_HOSTILE, x = TX, y = TY - 2 * 256,
           direction = 128, owner = 255 }
end
-- A pill shell 2 squares west flying east (from pill #1).
local function shell_other()
  return { type = OBJECT_SHOT, info = OBJECT_HOSTILE, x = TX - 2 * 256, y = TY,
           direction = 64, owner = 255 }
end
-- A tank shell 2 squares north flying south.
local function shell_tank()
  return { type = OBJECT_SHOT, info = OBJECT_HOSTILE, x = TX, y = TY - 2 * 256,
           direction = 128, owner = 5 }
end

local function goal(sub, extra)
  local g = { kind = "attack_pill", mx = 100, my = 95, target_id = 4, substate = sub }
  for k, v in pairs(extra or {}) do g[k] = v end
  return g
end

-- opts: carry, man, armour, tank, objects, goal
local function haul(opts)
  opts = opts or {}
  local state = opts.state or { tick = 26918 }
  state.goal = opts.goal
  state.perc = { nearest_hostile_tank = opts.tank and { dist = opts.tank } or nil }
  local info = { tankx = TX, tanky = TY, direction = 0, speed = 0,
                 armour = opts.armour or 40, shells = 40,
                 carried_pills = opts.carry or 1,
                 man_status = opts.man or C.LGM_INTANK, objects = opts.objects or {} }
  local h = G.haul_flee_eval(state, info, 100, 100, world())
  return h.triggered, h, state
end

C.HAUL_SPLIT_AIM_HOLD_EARLIER = true
local NOW = 26918

-- ── 1. knob ──────────────────────────────────────────────────────────────
print("1. knob")
do
  local D = dofile((SRC and (SRC .. "/") or "") .. "constants.lua")
  check("HAUL_SPLIT_AIM_HOLD_EARLIER default true", D.HAUL_SPLIT_AIM_HOLD_EARLIER == true)
  check("keel false", D.PRESETS.keel.HAUL_SPLIT_AIM_HOLD_EARLIER == false)
  check("mast false", D.PRESETS.mast.HAUL_SPLIT_AIM_HOLD_EARLIER == false)
end

local function held(why, age)
  return goal("aim", { _aim_locked = true, _aim_hold = why, _aim_hold_tick = NOW - (age or 0) })
end

-- ── 2. haul_split_earlier ────────────────────────────────────────────────
print("2. haul_split_earlier")
do
  check("aim + anger hold: earlier", G.haul_split_earlier(held("anger"), NOW) == "aim")
  check("aim + repair hold: earlier", G.haul_split_earlier(held("repair"), NOW) == "aim")
  check("aim + hold 2 ticks old: earlier", G.haul_split_earlier(held("anger", 2), NOW) == "aim")
  check("aim + hold 3 ticks old (stale): not earlier", G.haul_split_earlier(held("anger", 3), NOW) == nil)
  check("aim, no hold: not earlier", G.haul_split_earlier(goal("aim", { _aim_locked = true }), NOW) == nil)
  check("aim + hold, no now: not earlier", G.haul_split_earlier(held("anger")) == nil)
  local g = held("anger"); g.substate = "charge"
  check("hold mark on charge: not earlier", G.haul_split_earlier(g, NOW) == nil)
  C.HAUL_SPLIT_AIM_HOLD_EARLIER = false
  check("knob off: aim + hold not earlier", G.haul_split_earlier(held("anger"), NOW) == nil)
  C.HAUL_SPLIT_AIM_HOLD_EARLIER = true
end

-- ── 3. pretend carry in haul_flee_eval ───────────────────────────────────
print("3. pretend carry")
do
  local t, h = haul({ carry = 0, objects = { shell_tank() }, goal = held("anger") })
  check("aim hold + tank shell: haul", t == true, t)
  check("  level 0.25", h.level == 0.25, h.level)
  check("  pretend", h.pretend == true, h.pretend)
  check("  kind no_blocker", h.split_shell == "no_blocker", h.split_shell)
  t, h = haul({ carry = 0, objects = { shell_target() }, goal = held("repair") })
  check("aim hold + target pill shell: haul, src pill#4", t == true and h.shell_src == "pill#4", h.shell_src)
  t, h = haul({ carry = 0, goal = held("anger") })
  check("aim hold, calm: level 0.25, no haul", h.level == 0.25 and t == false, t)
  t, h = haul({ carry = 0, objects = { shell_tank() }, goal = goal("aim", { _aim_locked = true }) })
  check("aim no hold + tank shell: no haul, level 0", not t and h.level == 0, h.level)
  t, h = haul({ carry = 0, objects = { shell_tank() }, goal = held("anger", 5) })
  check("stale hold + tank shell: no haul", not t and h.level == 0, h.level)
  -- 1 pill aboard, builder in tank: aim hold = not protected, shell fires.
  t, h = haul({ carry = 1, objects = { shell_target() }, goal = held("anger") })
  check("carry 1 + aim hold + target shell: haul", t == true, t)
  t, h = haul({ carry = 1, objects = { shell_target() }, goal = goal("aim") })
  check("carry 1 + aim no hold + target shell: protected, no haul", t == false, t)
end

-- ── 4. knob off = old results ────────────────────────────────────────────
print("4. knob off")
do
  local function snap(h)
    local keys = {}
    for k in pairs(h) do keys[#keys + 1] = k end
    table.sort(keys)
    local out = {}
    for _, k in ipairs(keys) do out[#out + 1] = k .. "=" .. tostring(h[k]) end
    return table.concat(out, ",")
  end
  local ok, bad = true, ""
  for _, sh in ipairs({ {}, { shell_target() }, { shell_tank() } }) do
    for carry = 0, 2 do
      C.HAUL_SPLIT_AIM_HOLD_EARLIER = false
      local _, h0 = haul({ carry = carry, objects = sh, goal = held("anger") })
      local _, hr = haul({ carry = carry, objects = sh, goal = goal("aim", { _aim_locked = true }) })
      C.HAUL_SPLIT_AIM_HOLD_EARLIER = true
      if snap(h0) ~= snap(hr) then ok = false; bad = snap(h0) .. " vs " .. snap(hr) end
    end
  end
  check("knob off: hold mark changes nothing", ok, bad)
end

-- ── 5. aim_hold_mark + AIM_HOLD log ──────────────────────────────────────
print("5. aim_hold_mark")
do
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local g = goal("aim")
  local pill = { anger = 1.0, health = 3 }
  local info = { armour = 20 }
  G.aim_hold_mark(g, "anger", 100, pill, info)
  G.aim_hold_mark(g, "anger", 101, pill, info)
  check("mark set", g._aim_hold == "anger" and g._aim_hold_tick == 101, g._aim_hold_tick)
  local n = 0
  for _, l in ipairs(LOG) do if l:find("^AIM_HOLD ") then n = n + 1 end end
  if HAS_PRINT2 then
    check("edge: one line for two same-why calls", n == 1, n)
    check("  line fields", LOG[1] and LOG[1]:find("AIM_HOLD t=100 why=anger anger=1.00 hp=3 eta=1050 armour=20", 1, true) ~= nil, LOG[1])
  end
  G.aim_hold_mark(g, "repair", 102, pill, info)
  if HAS_PRINT2 then
    check("why change prints", #LOG == 2 and LOG[2]:find("why=repair", 1, true) ~= nil, LOG[2])
  end
  G.aim_hold_mark(g, nil, 103, { anger = 0.5, health = 3 }, info)
  check("end clears mark", g._aim_hold == nil and g._aim_hold_tick == nil)
  if HAS_PRINT2 then
    check("end prints why=none eta=0", #LOG == 3 and LOG[3]:find("why=none anger=0.50 hp=3 eta=0", 1, true) ~= nil, LOG[3])
  end
end

-- ── 6. attack.lua aim block wiring ───────────────────────────────────────
print("6. attack.lua wiring")
do
  local f = io.open((SRC and (SRC .. "/") or "") .. "attack.lua", "rb")
  local s = f:read("*a"); f:close()
  check("anger hold marks behind the knob",
    s:find('if C.HAUL_SPLIT_AIM_HOLD_EARLIER then require("goals").aim_hold_mark(goal, "anger", now, pill, info) end', 1, true) ~= nil)
  check("repair hold marks behind the knob",
    s:find('if C.HAUL_SPLIT_AIM_HOLD_EARLIER then require("goals").aim_hold_mark(goal, "repair", now, pill, info) end', 1, true) ~= nil)
  check("leave-aim clear",
    s:find('if goal._aim_hold and goal.substate ~= "aim" then', 1, true) ~= nil)
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
