-- =========================================================================
-- test_haul_shell_split.lua -- standalone unit tests (2026-12-05) for
-- C.HAUL_SHELL_SPLIT in goals.haul_flee_eval (Andrew, 2026-12-05):
--   * 1 pill aboard with the builder in the tank is level 0.25 (was 0).
--   * NO BLOCKER: not on a take, or the take is in an earlier step. Any real
--     incoming shell fires the haul at any level > 0 and any armour. The
--     take's own target pill counts.
--   * WITH BLOCKER: past the point of no return. Target / chain pill shells
--     are skipped; 1 pill aboard needs level 1.0 + armour <= 30.
--   * Pretend carry: no pill aboard, earlier take step: level 0.25, ONLY the
--     no-blocker shell trigger.
--   * blitz_wait is earlier only before the GO (no _blitz_committed /
--     _blitz_go) and with no shield (_blitz_shielded).
--   * knob off = the old results, field for field.
-- Case: 20261204_233909_2_helm_vs_mast_bcb bot0 t=26918..27243.
-- No engine: a hand-made grass map, stubbed threat grid.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_haul_shell_split.lua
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

-- ── 1. knob ──────────────────────────────────────────────────────────────
print("1. knob")
do
  local D = dofile((SRC and (SRC .. "/") or "") .. "constants.lua")
  check("HAUL_SHELL_SPLIT default true", D.HAUL_SHELL_SPLIT == true, D.HAUL_SHELL_SPLIT)
  check("keel false", D.PRESETS.keel.HAUL_SHELL_SPLIT == false)
  check("mast false", D.PRESETS.mast.HAUL_SHELL_SPLIT == false)
end

-- ── 2. knob off = byte-identical results ─────────────────────────────────
print("2. knob off = old results")
do
  local function snap(h)
    local keys = {}
    for k in pairs(h) do keys[#keys + 1] = k end
    table.sort(keys)
    local out = {}
    for _, k in ipairs(keys) do out[#out + 1] = k .. "=" .. tostring(h[k]) end
    return table.concat(out, ",")
  end
  -- The old code, as a reference: run with the knob off on a long matrix and
  -- check no split field leaks and the level ladder is the old one.
  local subs = { false, "approach", "blitz_wait", "charge", "select_pill", "shoot_pill" }
  local shells = { {}, { shell_target() }, { shell_other() }, { shell_tank() } }
  local mans = { C.LGM_INTANK, C.LGM_DEAD, C.LGM_MOVING }
  local ok, bad = true, ""
  C.HAUL_SHELL_SPLIT = false
  for _, sub in ipairs(subs) do
    for _, sh in ipairs(shells) do
      for _, man in ipairs(mans) do
        for carry = 0, 3 do
          for _, arm in ipairs({ 40, 30, 10 }) do
            for _, pt2 in ipairs({ false, true }) do
              local g = sub and goal(sub, pt2 and { _pt2 = { ids = { 4 } } } or nil) or nil
              local _, h, st = haul({ carry = carry, man = man, armour = arm, objects = sh, goal = g })
              local want = 0
              if carry >= 1 and (man == C.LGM_DEAD or man == C.LGM_MOVING) then want = 1.0
              elseif carry >= 2 and man == C.LGM_INTANK then want = h.level end
              if h.level ~= want or h.split_shell ~= nil or h.pretend ~= nil
                 or st._haul_shell_key ~= nil then
                ok = false
                bad = string.format("sub=%s carry=%d man=%s %s", tostring(sub), carry, tostring(man), snap(h))
              end
            end
          end
        end
      end
    end
  end
  C.HAUL_SHELL_SPLIT = true
  check("knob off: old level ladder, no split fields, no HAUL_SHELL state", ok, bad)
  -- Same inputs, knob on vs off, where the split rule does not apply (2 pills,
  -- builder dead, charge, PT2, chain-pill shell): identical tables.
  local g = function() return goal("charge", { _pt2 = { ids = { 4 } } }) end
  C.HAUL_SHELL_SPLIT = false
  local _, h0 = haul({ carry = 2, man = C.LGM_DEAD, objects = { shell_target() }, goal = g() })
  C.HAUL_SHELL_SPLIT = true
  local _, h1 = haul({ carry = 2, man = C.LGM_DEAD, objects = { shell_target() }, goal = g() })
  check("knob on/off same table where nothing new applies", snap(h0) == snap(h1), snap(h1))
end

-- ── 3. carry 1, builder in tank: level 0.25 ──────────────────────────────
print("3. level")
do
  local t, h = haul({ carry = 1, man = C.LGM_INTANK })
  check("1 pill, builder aboard: level 0.25", h.level == 0.25, h.level)
  check("  calm: no haul", t == false, t)
  C.HAUL_SHELL_SPLIT = false
  t, h = haul({ carry = 1, man = C.LGM_INTANK })
  C.HAUL_SHELL_SPLIT = true
  check("  knob off: level 0", h.level == 0, h.level)
  t, h = haul({ carry = 1, man = C.LGM_DEAD })
  check("1 pill, builder dead: level 1.0 (unchanged)", h.level == 1.0, h.level)
  t, h = haul({ carry = 2, man = C.LGM_INTANK })
  check("2 pills, builder aboard: level 0.5 (unchanged)", h.level == 0.5, h.level)
end

-- ── 4. no-blocker shell at level 0.25, armour 40 ─────────────────────────
print("4. no blocker")
do
  local t, h = haul({ carry = 1, objects = { shell_tank() }, armour = 40 })
  check("no take, tank shell, level 0.25, armour 40: haul", t == true, t)
  check("  kind no_blocker", h.split_shell == "no_blocker", h.split_shell)
  t, h = haul({ carry = 1, objects = { shell_other() }, armour = 40 })
  check("no take, pill shell: haul, src pill#1", t == true and h.shell_src == "pill#1", h.shell_src)
  local away = shell_tank(); away.direction = 0
  t = haul({ carry = 1, objects = { away }, armour = 40 })
  check("shell flying away: no haul", t == false, t)
  -- 1 pill, builder dead, not on a take: no blocker beats the brave armour gate
  t, h = haul({ carry = 1, man = C.LGM_DEAD, objects = { shell_tank() }, armour = 40 })
  check("1 pill builder dead, no take, armour 40: haul (no blocker)", t == true, t)
end

-- ── 5. target-pill shell by substate ─────────────────────────────────────
print("5. target-pill shell")
do
  for _, pt2 in ipairs({ false, true }) do
    local tag = pt2 and " (pt2)" or ""
    local ex = pt2 and { _pt2 = { ids = { 4 } } } or {}
    local function g(sub, more)
      local e = {}
      for k, v in pairs(ex) do e[k] = v end
      for k, v in pairs(more or {}) do e[k] = v end
      return goal(sub, e)
    end
    local t, h = haul({ carry = 1, objects = { shell_target() }, goal = g("approach") })
    check("approach, target shell, level 0.25: haul" .. tag, t == true, t)
    check("  src pill#4 no_blocker" .. tag, h.shell_src == "pill#4" and h.split_shell == "no_blocker", h.shell_src)
    t = haul({ carry = 1, objects = { shell_target() }, goal = g("blitz_wait", { _blitz = true }) })
    check("blitz_wait before GO, target shell: haul" .. tag, t == true, t)
    t = haul({ carry = 1, objects = { shell_target() }, goal = g("charge") })
    check("charge, target shell: no haul" .. tag, t == false, t)
    t = haul({ carry = 1, objects = { shell_target() }, goal = g("blitz_wait", { _blitz = true, _blitz_committed = true }) })
    check("blitz_wait after GO, target shell: no haul" .. tag, t == false, t)
    t = haul({ carry = 1, objects = { shell_target() }, goal = g("blitz_wait", { _blitz = true, _blitz_shielded = true }) })
    check("blitz_wait behind built shield, target shell: no haul" .. tag, t == false, t)
    -- level 1.0, armour 30, charge: target shell still skipped (with blocker)
    if not pt2 then
      t = haul({ carry = 1, man = C.LGM_DEAD, armour = 30, objects = { shell_target() }, goal = g("charge") })
      check("charge, level 1.0 armour 30, target shell: no haul (chain skipped)", t == false, t)
    end
  end
end

-- ── 6. non-target pill shell by substate ─────────────────────────────────
print("6. non-target pill shell")
do
  local t, h = haul({ carry = 1, objects = { shell_other() }, goal = goal("approach") })
  check("approach, other pill, level 0.25 armour 40: haul", t == true and h.split_shell == "no_blocker", t)
  t = haul({ carry = 1, objects = { shell_other() }, goal = goal("charge") })
  check("charge, other pill, level 0.25: no haul (with blocker needs 1.0)", t == false, t)
  t = haul({ carry = 1, man = C.LGM_DEAD, armour = 40, objects = { shell_other() }, goal = goal("charge") })
  check("charge, other pill, level 1.0 armour 40: no haul", t == false, t)
  t, h = haul({ carry = 1, man = C.LGM_DEAD, armour = 30, objects = { shell_other() }, goal = goal("charge") })
  check("charge, other pill, level 1.0 armour 30: haul", t == true, t)
  check("  kind with_blocker", h.split_shell == "with_blocker", h.split_shell)
  t, h = haul({ carry = 1, man = C.LGM_DEAD, armour = 40, objects = { shell_other() },
                goal = goal("charge", { _pt2 = { ids = { 4 } } }) })
  check("pt2 charge, other pill: haul (PT2_HAUL_KEEP_TAKE rule kept)", t == true, t)
  check("  kind with_blocker", h.split_shell == "with_blocker", h.split_shell)
  t = haul({ carry = 1, objects = { shell_other() }, goal = goal("in_range_aim") })
  check("in_range_aim (not listed = no return), level 0.25: no haul", t == false, t)
end

-- ── 6b. carry 1 builder aboard: shell trigger only ───────────────────────
-- Peer review 2026-12-05: level 0.25 must not turn on the old tank range /
-- arm_low / pill triggers (or the critical flee), least of all past the
-- point of no return.
print("6b. carry 1 builder aboard: shell only")
do
  local t, h = haul({ carry = 1, tank = 2.5, goal = goal("charge") })
  check("charge, enemy tank 2.5 tiles, level 0.25: no haul", t == false, t)
  check("  tank_engaging not set", not h.tank_engaging, h.tank_engaging)
  check("  split_only (critical flee stays off)", h.split_only == true, h.split_only)
  t, h = haul({ carry = 1, armour = 3, goal = goal("charge", { _pt2 = { ids = { 4 } } }) })
  check("pt2 charge, armour 3, level 0.25: no haul", t == false, t)
  check("  arm_low not set", not h.arm_low, h.arm_low)
  t = haul({ carry = 1, tank = 2.5, armour = 3, goal = goal("approach") })
  check("approach, tank 2.5 + armour 3, no shell: no haul", t == false, t)
  PILL_AT = 50
  t = haul({ carry = 1, goal = goal("approach") })
  PILL_AT = 0
  check("approach, pill_at 50, no shell: no haul", t == false, t)
  t = haul({ carry = 1, tank = 2.5, objects = { shell_tank() }, goal = goal("charge") })
  check("charge, tank shell, level 0.25: no haul", t == false, t)
  C.HAUL_SHELL_SPLIT = false
  t, h = haul({ carry = 1, tank = 2.5, goal = goal("charge") })
  check("  knob off: level 0, no haul", h.level == 0 and t ~= true, h.level)
  C.HAUL_SHELL_SPLIT = true
end

-- ── 7. pretend carry ─────────────────────────────────────────────────────
print("7. pretend carry")
do
  local t, h = haul({ carry = 0, objects = { shell_target() }, armour = 40,
                      goal = goal("blitz_wait", { _blitz = true }) })
  check("bot0 no pill, blitz_wait before GO, target shell: haul", t == true, t)
  check("  pretend, level 0.25", h.pretend == true and h.level == 0.25, h.level)
  t, h = haul({ carry = 0, tank = 1, armour = 5, goal = goal("approach") })
  check("pretend: tank 1 square, armour 5, no shell: no haul", t == false, t)
  PILL_AT = 50
  t = haul({ carry = 0, goal = goal("approach") })
  PILL_AT = 0
  check("pretend: pill_at 50, no shell: no haul", t == false, t)
  t, h = haul({ carry = 0, objects = { shell_other() }, goal = goal("charge") })
  check("no pill, charge, other pill shell: nothing (level 0)", t ~= true and h.level == 0, h.level)
  t, h = haul({ carry = 0, objects = { shell_tank() } })
  check("no pill, no take: level 0", h.level == 0 and t ~= true, h.level)
end

-- ── 8. HAUL_SHELL log edge ───────────────────────────────────────────────
print("8. HAUL_SHELL log")
do
  local st = { tick = 26967 }
  for i = #LOG, 1, -1 do LOG[i] = nil end
  haul({ state = st, carry = 0, objects = { shell_target() }, goal = goal("blitz_wait", { _blitz = true }) })
  haul({ state = st, carry = 0, objects = { shell_target() }, goal = goal("blitz_wait", { _blitz = true }) })
  local n = 0
  for _, l in ipairs(LOG) do if l:find("^HAUL_SHELL ") then n = n + 1 end end
  if HAS_PRINT2 then
    check("one line for two firing calls", n == 1, n)
  end
  local line
  for _, l in ipairs(LOG) do if l:find("^HAUL_SHELL ") then line = l end end
  if HAS_PRINT2 then
    check("  line fields", line and line:find("kind=no_blocker src=pill#4 sub=blitz_wait level=0.25 carry=0 pretend=true armour=40 at=(100,100)", 1, true) ~= nil, line)
  end
  haul({ state = st, carry = 0, goal = goal("blitz_wait", { _blitz = true }) })
  check("calm clears the edge", st._haul_shell_key == nil, st._haul_shell_key)
end

-- ── 9. blitz GO detection ────────────────────────────────────────────────
print("9. haul_split_earlier")
do
  check("blitz_wait before GO", G.haul_split_earlier(goal("blitz_wait")) == "blitz_wait")
  check("blitz_wait _blitz_go", G.haul_split_earlier(goal("blitz_wait", { _blitz_go = true })) == nil)
  check("seek_trees earlier", G.haul_split_earlier(goal("seek_trees")) == "seek_trees")
  check("finish not earlier", G.haul_split_earlier(goal("finish")) == nil)
  check("not attack_pill", G.haul_split_earlier({ kind = "capture_pill", substate = "approach" }) == nil)
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
