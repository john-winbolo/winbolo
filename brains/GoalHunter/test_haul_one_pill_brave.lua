-- =========================================================================
-- test_haul_one_pill_brave.lua -- standalone unit tests (2026-12-04) for
-- C.HAUL_ONE_PILL_BRAVE in goals.haul_flee_eval: with exactly 1 pill aboard
-- and our builder out or dead, the pill stamp fires the haul only at
-- HAUL_ONE_PILL_BRAVE_PILL_AT or more, and a shell really coming at the tank
-- fires it only at HAUL_ONE_PILL_BRAVE_SHELL_ARMOUR armour or less. Tank
-- range and low armour are as before; 2+ pills aboard is unchanged.
--   1. knobs: on by default, off in KEEL and MAST; the two values.
--   2. calm pill stamp (pill_at 5), no tank, full armour: no haul.
--   3. pill stamp at the need (20): haul.
--   4. enemy tank inside range: haul.
--   5. low armour: haul.
--   6. a shell coming at the tank: haul only at armour <= 30.
--   7. 2 pills aboard, builder dead, pill_at 5: haul (unchanged).
--   8. knob off: haul on pill_at 5 (the old way).
--   9. builder in the tank, 1 pill: no haul level.
--  10. the HAUL_BRAVE1 edge state.
-- No engine: a hand-made grass map, stubbed threat grid.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_haul_one_pill_brave.lua
-- Against the stripped production copies, run it from opt/:
--   cd opt && <luajit> ../test_haul_one_pill_brave.lua
-- Against older sources (to show the test fails there):
--   <luajit> test_haul_one_pill_brave.lua src=<dir with the old .lua files>
-- =========================================================================

local SRC
for _, a in ipairs(arg or {}) do
  local v = a:match("^src=(.+)$")
  if v then SRC = v end
end
package.path = (SRC and (SRC .. "/?.lua;") or "") .. "./?.lua;" .. package.path

if math.atan2 then
  local _a1, _a2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _a1(y) else return _a2(y, x) end end
end
package.loaded["print2"] = setmetatable({ set_tick = function() end }, { __call = function() end })
_G.print2 = _G.print2 or function() end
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
local PILL_AT = 5
threat.pill_at = function() return PILL_AT end

local TX, TY = 100 * 256 + 128, 100 * 256 + 128   -- the tank, square centre

-- opts: carry, man, armour, tank (enemy tank distance in squares), objects
local function haul(opts)
  opts = opts or {}
  local state = opts.state or { tick = 8297 }
  state.perc = { nearest_hostile_tank = opts.tank and { dist = opts.tank } or nil }
  local info = { tankx = TX, tanky = TY, direction = 0, speed = 0,
                 armour = opts.armour or 40, shells = 40,
                 carried_pills = opts.carry or 1,
                 man_status = opts.man or C.LGM_DEAD, objects = opts.objects or {} }
  local h = G.haul_flee_eval(state, info, 100, 100, { pills = {} })
  return h.triggered, h, state
end

-- A hostile tank shell 2 squares north of the tank, flying south at it.
local function shell_in()
  return { type = OBJECT_SHOT, info = OBJECT_HOSTILE, x = TX, y = TY - 2 * 256,
           direction = 128, owner = 5 }
end

-- ── 1. knobs ─────────────────────────────────────────────────────────────
print("1. knobs")
do
  local D = dofile((SRC and (SRC .. "/") or "") .. "constants.lua")
  check("HAUL_ONE_PILL_BRAVE default true", D.HAUL_ONE_PILL_BRAVE == true, D.HAUL_ONE_PILL_BRAVE)
  check("keel false", D.PRESETS.keel.HAUL_ONE_PILL_BRAVE == false)
  check("mast false", D.PRESETS.mast.HAUL_ONE_PILL_BRAVE == false)
  check("HAUL_ONE_PILL_BRAVE_PILL_AT 20 (Andrew)", D.HAUL_ONE_PILL_BRAVE_PILL_AT == 20,
        D.HAUL_ONE_PILL_BRAVE_PILL_AT)
  check("HAUL_ONE_PILL_BRAVE_SHELL_ARMOUR 30 (Andrew)", D.HAUL_ONE_PILL_BRAVE_SHELL_ARMOUR == 30,
        D.HAUL_ONE_PILL_BRAVE_SHELL_ARMOUR)
end
-- HAUL_SHELL_SPLIT (2026-12-05) changes the shell rule off a take and gives
-- 1 pill + builder aboard level 0.25; test_haul_shell_split.lua covers it.
-- This file pins the HAUL_ONE_PILL_BRAVE rule on its own.
C.HAUL_SHELL_SPLIT = false
C.HAUL_ONE_PILL_BRAVE = true
C.HAUL_ONE_PILL_BRAVE_PILL_AT = C.HAUL_ONE_PILL_BRAVE_PILL_AT or 20
C.HAUL_ONE_PILL_BRAVE_SHELL_ARMOUR = C.HAUL_ONE_PILL_BRAVE_SHELL_ARMOUR or 30

-- ── 2. calm pill stamp ───────────────────────────────────────────────────
print("2. calm pill stamp (Bob's Country Bunker t=8297)")
do
  PILL_AT = 5
  local t, h = haul({})
  check("1 pill, builder dead, pill_at 5, armour 40, no tank: no haul", t == false, t)
  check("  level 1.0", h.level == 1.0, h.level)
  t = haul({ man = C.LGM_MOVING })
  check("builder out farming: no haul", t == false, t)
end

-- ── 3. pill stamp at the need ────────────────────────────────────────────
print("3. pill stamp at the need")
do
  PILL_AT = 20
  local t, h = haul({})
  check("pill_at 20: haul", t == true, t)
  check("  pill_shooting", h.pill_shooting == true, h.pill_shooting)
  PILL_AT = 19.9
  t = haul({})
  check("pill_at 19.9: no haul", t == false, t)
  PILL_AT = 5
end

-- ── 4. enemy tank inside range ───────────────────────────────────────────
print("4. enemy tank inside range")
do
  local t = haul({ tank = 5 })
  check("tank 5 squares away: haul", t == true, t)
  t = haul({ tank = 13 })
  check("tank 13 squares away: no haul", t == false, t)
end

-- ── 5. low armour ────────────────────────────────────────────────────────
print("5. low armour")
do
  local t = haul({ armour = C.ARMOUR_LOW })
  check("armour at ARMOUR_LOW: haul", t == true, t)
end

-- ── 6. a shell coming at the tank ────────────────────────────────────────
print("6. shell coming at the tank")
do
  local t, h = haul({ objects = { shell_in() }, armour = 40 })
  check("shell coming, armour 40: no haul", t == false, t)
  check("  source tank#5", h.shell_src == "tank#5", h.shell_src)
  t, h = haul({ objects = { shell_in() }, armour = 30 })
  check("shell coming, armour 30: haul", t == true, t)
  check("  brave_shell", h.brave_shell == true, h.brave_shell)
  PILL_AT = 0
  t = haul({ objects = { shell_in() }, armour = 30 })
  check("shell coming, no pill stamp, armour 30: haul (the old rule did not)", t == true, t)
  PILL_AT = 5
  local away = shell_in(); away.direction = 0
  t = haul({ objects = { away }, armour = 30 })
  check("shell flying away, armour 30: no haul", t == false, t)
end

-- ── 7. 2 pills aboard ────────────────────────────────────────────────────
print("7. 2 pills aboard")
do
  local t, h = haul({ carry = 2 })
  check("2 pills, builder dead, pill_at 5: haul (unchanged)", t == true, t)
  check("  no brave fields", h.pill_need == nil and h.brave_shell == nil, h.pill_need)
end

-- ── 8. knob off ──────────────────────────────────────────────────────────
print("8. knob off")
do
  C.HAUL_ONE_PILL_BRAVE = false
  local t, h = haul({})
  local t2 = haul({ objects = { shell_in() }, armour = 30 })
  PILL_AT = 0
  local t3 = haul({ objects = { shell_in() }, armour = 30 })
  PILL_AT = 5
  C.HAUL_ONE_PILL_BRAVE = true
  check("knob off, pill_at 5: haul (the old way)", t == true, t)
  check("  no brave fields", h.pill_need == nil and h.shell_src == nil, h.pill_need)
  check("knob off, shell + pill_at 5: haul", t2 == true, t2)
  check("knob off, shell, no pill stamp: no haul (the old way)", t3 == false, t3)
end

-- ── 9. builder in the tank ───────────────────────────────────────────────
print("9. builder in the tank")
do
  local t, h = haul({ man = C.LGM_INTANK })
  check("1 pill, builder aboard: no haul level", h.level == 0 and not t, h.level)
end

-- ── 10. HAUL_BRAVE1 edge state ───────────────────────────────────────────
print("10. HAUL_BRAVE1 edge state")
do
  local st = { tick = 1 }
  haul({ state = st })
  check("brave keeps the capture: why=pill_at", st._haul_brave1_why == "pill_at", st._haul_brave1_why)
  PILL_AT = 0
  haul({ state = st })
  check("no stamp, nothing to keep: why cleared", st._haul_brave1_why == nil, st._haul_brave1_why)
  haul({ state = st, objects = { shell_in() }, armour = 30 })
  check("shell fires where old did not: why=shell", st._haul_brave1_why == "shell", st._haul_brave1_why)
  PILL_AT = 5
  haul({ state = st, carry = 2 })
  check("2 pills: why cleared", st._haul_brave1_why == nil, st._haul_brave1_why)
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
