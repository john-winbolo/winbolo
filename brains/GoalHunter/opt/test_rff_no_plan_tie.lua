-- =========================================================================
-- test_rff_no_plan_tie.lua -- standalone unit test (2026-12-11) for
-- C.REFUEL_FIRE_PAD_TIE (refuel_fire_fallback.lua M.pad_hit).
--
-- The tank refuels on a pad that a calm, never-shot pill reaches, and the
-- base shield has no plan (base_shield_pick returns nil). Perception names
-- a fire source only for a pill with anger over 0.3, so before the fix no
-- hit was tied to the pill and the tank sat on the pad through 6 hits
-- (armour 25 -> 1). Checks:
--   A. pill not in pill_threats (old Manhattan range), knob on: abort on
--      the first hit, trig=hit#1(pad), why=no_wall_spot;
--   B. pill in pill_threats with anger 0, knob on: the same;
--   C. control: named fire source (anger 0.9): abort, trig=hit#1;
--   D. knob off: case B keeps the old rule (no abort over 6 hits);
--   E. a pill out of reach of the pad: a hit ties to nothing (no abort);
--   F. MAST and KEEL presets set the knob false.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_rff_no_plan_tie.lua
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

package.loaded["builder"] = {
  base_shield_pick = function() return nil end,   -- no shield plan
  bss_forests = function() return {} end,
}
local CLEARED = {}
package.loaded["attack"] = {
  clear_attack_goal = function(state, reason)
    CLEARED[#CLEARED + 1] = reason
    state.goal = { kind = "none" }
  end,
}
package.loaded["haul_avoid"] = {
  route = function() return {}, "line" end,
  fire_pills = function() return {} end,
  fires_on = function() return false end,
}

local C = require("constants")
local U = require("util")
local RFF = require("refuel_fire_fallback")
C.REFUEL_FIRE_FALLBACK = true
C.REFUEL_PAD_PARK = false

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

local NOW, PX, PY = 5000, 100, 100
local function setup(dx, dy, in_threats, anger, fire_src)
  LOG, CLEARED = {}, {}
  local pill = { mx = PX + dx, my = PY + dy, owner = "neutral", health = 15, anger = anger }
  local state = {
    tick = NOW,
    goal = { kind = "refuel_at_base", mx = PX, my = PY, target_id = 0 },
    builder = { mode = "idle" },
    took_damage_this_tick = false,
    perc = { pill_threats = {} },
  }
  if in_threats then
    state.perc.pill_threats[1] = { pill = pill, id = 1, dist = U.edist(pill.mx, pill.my, PX, PY), anger = anger }
  end
  if fire_src then state.perc.fire_source_mx, state.perc.fire_source_my = pill.mx, pill.my end
  local world = { pills = { [1] = pill }, bases = { [0] = { mx = PX, my = PY, owner = "friendly" } } }
  local info = { tankx = wu(PX), tanky = wu(PY), armour = 25, trees = 4, man_status = C.LGM_INTANK }
  return state, world, info
end

-- Arrive, then 6 pill hits 100 brain ticks apart, armour -4 each. Returns
-- the hit number that ended the refuel goal, or nil.
local function run(state, world, info)
  RFF.tick(state, world, info, NOW)
  for i = 1, 6 do
    for k = 1, 99 do state.took_damage_this_tick = false; RFF.tick(state, world, info, NOW + i * 100 - 100 + k) end
    state.took_damage_this_tick = true
    info.armour = info.armour - 4
    RFF.tick(state, world, info, NOW + i * 100)
    if state.goal.kind ~= "refuel_at_base" then return i end
  end
  return nil
end
local function blocked(state) return state.blocked and state.blocked[U.mkey(PX, PY)] end

C.REFUEL_FIRE_PAD_TIE = true

print("A. pill (-5,-5) not in pill_threats, anger 0, knob on")
do
  local state, world, info = setup(-5, -5, false, 0, false)
  local n = run(state, world, info)
  if HAS_PRINT2 then
    check("A: arrival logs why=no_plan", count("REFUEL_FIRE_SHIELD_WAIT.*why=no_plan") == 1)
  end
  check("A: aborts on the first hit", n == 1, n)
  check("A: pad blocked", blocked(state) ~= nil)
  if HAS_PRINT2 then
    check("A: abort tied through the pad", count("REFUEL_FIRE_ABORT.*trig=hit#1%(pad%) why=no_wall_spot") == 1, LOG[#LOG])
  end
end

print("B. pill (-5,-5) in pill_threats, anger 0 (no fire source), knob on")
do
  local state, world, info = setup(-5, -5, true, 0, false)
  local n = run(state, world, info)
  check("B: aborts on the first hit", n == 1, n)
  if HAS_PRINT2 then
    check("B: abort why=no_wall_spot", count("REFUEL_FIRE_ABORT.*trig=hit#1%(pad%) why=no_wall_spot") == 1, LOG[#LOG])
  end
end

print("C. control: named fire source, anger 0.9")
do
  local state, world, info = setup(-5, -5, true, 0.9, true)
  local n = run(state, world, info)
  check("C: aborts on the first hit", n == 1, n)
  if HAS_PRINT2 then
    check("C: trig=hit#1 (perception tie)", count("REFUEL_FIRE_ABORT.*trig=hit#1 why=no_wall_spot") == 1, LOG[#LOG])
  end
end

print("D. knob off: case B keeps the old rule")
do
  C.REFUEL_FIRE_PAD_TIE = false
  local state, world, info = setup(-5, -5, true, 0, false)
  local n = run(state, world, info)
  check("D: no abort over 6 hits", n == nil and count("REFUEL_FIRE_ABORT") == 0, n)
  check("D: pad not blocked", blocked(state) == nil)
  C.REFUEL_FIRE_PAD_TIE = true
end

print("E. pill out of reach of the pad (-9,-9): no tie")
do
  local state, world, info = setup(-9, -9, false, 0, false)
  local n = run(state, world, info)
  check("E: no abort", n == nil and count("REFUEL_FIRE_ABORT") == 0, n)
end

print("F. presets")
check("F: MAST preset sets REFUEL_FIRE_PAD_TIE false", C.PRESETS.mast and C.PRESETS.mast.REFUEL_FIRE_PAD_TIE == false)
check("F: KEEL preset sets REFUEL_FIRE_PAD_TIE false", C.PRESETS.keel.REFUEL_FIRE_PAD_TIE == false)
for _, k in ipairs({ "keel_focus", "keel_focus_raw", "keel_focus_loose", "keel_focus_bench" }) do
  if C.PRESETS[k] then check("F: " .. k .. " false", C.PRESETS[k].REFUEL_FIRE_PAD_TIE == false) end
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
