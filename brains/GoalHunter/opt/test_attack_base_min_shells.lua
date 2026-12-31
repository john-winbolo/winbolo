-- =========================================================================
-- test_attack_base_min_shells.lua -- standalone unit tests for knob
-- C.ATTACK_BASE_MIN_SHELLS_GATE / C.ATTACK_BASE_MIN_SHELLS (2026-12-13,
-- hvm6 Chew Toy 3 g35 p0 t=43760): no NEW attack_base or capture_base
-- below 10 shells. A take already running on the same base is kept.
--   * goals.base_take_shell_gated: enemy base below 10 = gated, 10+ = allowed
--   * a NEUTRAL base is never gated, even at 0 shells
--   * a running take on the same base (either kind) is never gated
--   * other goal kinds are never gated
--   * preset=mast / preset=keel turn the gate off (old behaviour)
--   * goal_selection reads the gate; the init.lua startup neutral capture
--     does not (neutral bases are exempt)
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_attack_base_min_shells.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C = require("constants")
local G = require("goals")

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

-- Base #1 (115,140) is enemy-owned, #2 (90,100) enemy, #3 (60,60) neutral.
local WORLD = { bases = {
  [1] = { mx = 115, my = 140, owner = "hostile", health = 5 },
  [2] = { mx = 90,  my = 100, owner = "hostile", health = 5 },
  [3] = { mx = 60,  my = 60,  owner = "neutral", health = 9 },
} }
local ID_AT = { ["115,140"] = 1, ["90,100"] = 2, ["60,60"] = 3 }
local function goal(kind, mx, my)
  return { kind = kind, mx = mx, my = my, target_id = ID_AT[mx .. "," .. my] }
end

-- The call-site test goal_selection makes (goals.lua, pool skip chain).
local function blocked(cur, cand, shells)
  return (C.ATTACK_BASE_MIN_SHELLS_GATE
          and G.base_take_shell_gated(cur, cand, shells, WORLD)) and true or false
end

print("knob defaults")
check("ATTACK_BASE_MIN_SHELLS_GATE on (HELM)", C.ATTACK_BASE_MIN_SHELLS_GATE == true,
      C.ATTACK_BASE_MIN_SHELLS_GATE)
check("ATTACK_BASE_MIN_SHELLS = 10", C.ATTACK_BASE_MIN_SHELLS == 10, C.ATTACK_BASE_MIN_SHELLS)
check("PRESETS.mast off", C.PRESETS.mast.ATTACK_BASE_MIN_SHELLS_GATE == false,
      C.PRESETS.mast.ATTACK_BASE_MIN_SHELLS_GATE)
check("PRESETS.keel off", C.PRESETS.keel.ATTACK_BASE_MIN_SHELLS_GATE == false,
      C.PRESETS.keel.ATTACK_BASE_MIN_SHELLS_GATE)

print("g35 shape: no base goal, 8 shells, attack_base toward (115,140)")
local ab = goal("attack_base", 115, 140)
local cb = goal("capture_base", 115, 140)
local refuel = goal("refuel_at_base", 120, 140)
check("attack_base at 8 shells: no start", blocked(refuel, ab, 8) == true)
check("capture_base at 8 shells: no start", blocked(refuel, cb, 8) == true)
check("attack_base, no current goal, 0 shells: no start", blocked(nil, ab, 0) == true)
check("attack_base, shells nil: no start", blocked(nil, ab, nil) == true)
check("attack_base at 9 shells: no start", blocked(nil, ab, 9) == true)
check("attack_base at 10 shells: start allowed", blocked(nil, ab, 10) == false)
check("capture_base at 10 shells: start allowed", blocked(nil, cb, 10) == false)
check("attack_base at 40 shells: start allowed", blocked(refuel, ab, 40) == false)

print("running take on the same base is kept")
check("attack_base running, 3 shells: kept", blocked(ab, goal("attack_base", 115, 140), 3) == false)
check("attack_base -> capture_base same base, 0 shells: kept",
      blocked(ab, goal("capture_base", 115, 140), 0) == false)
check("capture_base -> attack_base same base (restock), 4 shells: kept",
      blocked(cb, goal("attack_base", 115, 140), 4) == false)
check("attack_base running, other base at 3 shells: no start",
      blocked(ab, goal("attack_base", 90, 100), 3) == true)
check("capture_base running, other base at 3 shells: no start",
      blocked(cb, goal("capture_base", 90, 100), 3) == true)

print("neutral bases are never gated; enemy bases are")
local ncb = goal("capture_base", 60, 60)
local nab = goal("attack_base", 60, 60)
check("neutral capture_base at 0 shells: start allowed", blocked(nil, ncb, 0) == false)
check("neutral capture_base at 5 shells, other base running: allowed",
      blocked(ab, ncb, 5) == false)
check("neutral attack_base at 0 shells: start allowed", blocked(refuel, nab, 0) == false)
check("enemy capture_base at 0 shells: no start", blocked(nil, cb, 0) == true)
check("enemy attack_base at 9 shells: no start", blocked(nil, ab, 9) == true)
check("base not in world at 3 shells: no start (gate holds)",
      blocked(nil, { kind = "attack_base", mx = 1, my = 1, target_id = 99 }, 3) == true)

print("other goal kinds are never gated")
for _, k in ipairs({ "refuel_at_base", "attack_pill", "capture_pill", "attack_tank",
                     "flee_to_base", "defend_pill" }) do
  check(k .. " at 0 shells: allowed", blocked(nil, goal(k, 115, 140), 0) == false)
end

print("preset=mast / preset=keel = old behaviour")
for _, pname in ipairs({ "mast", "keel" }) do
  local saved = C.ATTACK_BASE_MIN_SHELLS_GATE
  C.ATTACK_BASE_MIN_SHELLS_GATE = C.PRESETS[pname].ATTACK_BASE_MIN_SHELLS_GATE
  check(pname .. ": attack_base at 0 shells allowed", blocked(nil, ab, 0) == false)
  check(pname .. ": capture_base at 5 shells allowed", blocked(refuel, cb, 5) == false)
  C.ATTACK_BASE_MIN_SHELLS_GATE = saved
end

print("call sites read the gate")
local function slurp(f)
  local h = assert(io.open(f, "rb")); local s = h:read("*a"); h:close(); return s
end
local gsrc = slurp("goals.lua")
-- \r?: lua_strip writes the opt/ copy of goals.lua with CRLF line ends
check("goal_selection skips gated rows",
      gsrc:find("if C.ATTACK_BASE_MIN_SHELLS_GATE and entry.goal\r?\n%s*and M.base_take_shell_gated%(state.goal, entry.goal, info.shells, world%) then") ~= nil)
local isrc = slurp("init.lua")
check("init.lua startup neutral capture is not gated",
      isrc:find("ATTACK_BASE_MIN_SHELLS_GATE never gates this", 1, true) ~= nil
      and isrc:find("if best_b and not", 1, true) == nil)

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
