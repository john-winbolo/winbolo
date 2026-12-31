-- =========================================================================
-- test_swerve_kill_skip.lua — standalone unit tests (2026-12-18) for
-- C.SWERVE_KILL_SKIP / C.SWERVE_KILL_SKIP_MAX_SHELLS (attack.lua
-- kill_swerve_skip, called at the three pill-dead kill swerve entries).
-- The case: hvm20 r01_g29_oil, bot0 brain t=30368. p0 at (122,116) killed
-- enemy pill #14 at (117,121). No shell was coming, so the kill swerve
-- never armed and ran 50 ticks (SWERVE_TIMEOUT t=30418) while the enemy
-- builder at (117,122) came to rebuild #14.
--   1. knob on, no shells: skip; the goal is capture_pill on #14 now,
--      with kill_grab and a kill claim.
--   2. knob on, 2 shells coming at the tank: skip (2 <= max 2).
--   3. knob on, 3 shells coming: no skip (the swerve runs).
--   4. shells that miss the tank do not count.
--   5. knob off: no skip, the goal is not touched.
--   6. max = 0: one shell coming is enough to swerve.
--   7. the three kill entries (charge, engage, shoot_pill_ppt) call it.
--   8. presets: KEEL and MAST false, default true, max 2.
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_swerve_kill_skip.lua
-- Against the stripped production copies, run it from opt/:
--   cd opt && <luajit> ../test_swerve_kill_skip.lua
-- (the print2 lines are stripped there, so the log checks are skipped).
-- =========================================================================

package.path = "./?.lua;" .. package.path

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end },
  { __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })

if not math.atan2 then math.atan2 = function(y, x) return math.atan(y, x) end end

_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE, _G.OBJECT_NEUTRAL = 1, 2
_G.BUILDMODE_FARM, _G.BUILDMODE_PBOX = 1, 3

local C  = require("constants")
local A  = require("attack")

local DEF_ON, DEF_MAX = C.SWERVE_KILL_SKIP, C.SWERVE_KILL_SKIP_MAX_SHELLS

local SRC
do
  local f = io.open("attack.lua", "r")
  SRC = f and f:read("*a") or ""
  if f then f:close() end
end
local HAS_LOGS = SRC:find("SWERVE_SKIP t=%d site=%s mode=kill", 1, true) ~= nil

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
local function logged(pat)
  for i = 1, #LOG do if LOG[i]:find(pat) then return LOG[i] end end
  return nil
end

-- Fixture: tank (122,116) stopped, enemy pill #14 dead at (117,121).
local TMX, TMY, PMX, PMY = 122, 116, 117, 121
local TX, TY = TMX * 256 + 128, TMY * 256 + 128
-- A hostile shell 2.5 tiles north of the tank, heading south (dir 128):
-- it WILL hit. `dx` moves it sideways (in WU) so it misses.
local function shell(dx)
  return { type = OBJECT_SHOT, info = OBJECT_HOSTILE, x = TX + (dx or 0), y = TY - 640,
           direction = 128, owner = 2 }
end
local function mk(objs)
  local p14 = { mx = PMX, my = PMY, health = 0, owner = "hostile", anger = 0 }
  local world = { pills = { [14] = p14 }, pill_at = {}, bases = {}, base_at = {} }
  world.pill_at[PMY * 256 + PMX] = { { pill = p14, id = 14 } }
  local state = { player_number = 0, tick = 30368,
                  goal = { kind = "attack_pill", mx = PMX, my = PMY, target_id = 14,
                           substate = "charge" } }
  local info = { tankx = TX, tanky = TY, armour = 40, shells = 29, speed = 0, direction = 162,
                 trees = 18, player_number = 0, man_status = C.LGM_INTANK,
                 objects = objs or {} }
  return state, world, info
end
local function run(objs, on, max)
  C.SWERVE_KILL_SKIP = on
  C.SWERVE_KILL_SKIP_MAX_SHELLS = max
  local state, world, info = mk(objs)
  for i = #LOG, 1, -1 do LOG[i] = nil end
  _G.BRAIN_DEBUG_MODE = true
  local took = A.kill_swerve_skip(state.goal, state, world, info, state.tick, "charge")
  _G.BRAIN_DEBUG_MODE = nil
  return took, state
end

print("test_swerve_kill_skip")
print(string.format("  (print2 checks %s)", HAS_LOGS and "on" or "skipped: stripped copy"))

-- 1. knob on, no shells.
do
  local took, state = run({}, true, 2)
  check("1 no shells: skip", took == true, took)
  check("1 goal is capture_pill", state.goal.kind == "capture_pill", state.goal.kind)
  check("1 target #14", state.goal.target_id == 14, state.goal.target_id)
  check("1 goal at the pill", state.goal.mx == PMX and state.goal.my == PMY)
  check("1 kill_grab", state.goal.kill_grab == true)
  check("1 no swerve substate", state.goal.substate == nil, state.goal.substate)
  check("1 kill claim on #14", state.kill_pickup and state.kill_pickup.id == 14)
  check("1 replan raised", state._force_replan_reason ~= nil)
  if HAS_LOGS then
    check("1 log SWERVE_SKIP shells=0 max=2 -> capture",
      logged("SWERVE_SKIP t=30368 site=charge mode=kill shells=0 max=2 tid=14 %-> capture") ~= nil)
    check("1 handoff log reason=no_threat", logged("reason=no_threat pill_dead=1 handoff=true") ~= nil)
  end
end

-- 2. two shells coming: still skip.
do
  local took, state = run({ shell(0), shell(40) }, true, 2)
  check("2 two shells: skip", took == true, took)
  check("2 goal is capture_pill", state.goal.kind == "capture_pill", state.goal.kind)
  if HAS_LOGS then check("2 log shells=2", logged("mode=kill shells=2 max=2") ~= nil) end
end

-- 3. three shells coming: swerve.
do
  local took, state = run({ shell(0), shell(40), shell(-40) }, true, 2)
  check("3 three shells: no skip", took == false, took)
  check("3 goal untouched", state.goal.kind == "attack_pill" and state.goal.substate == "charge")
  check("3 no kill claim", state.kill_pickup == nil)
  if HAS_LOGS then check("3 log -> swerve", logged("SWERVE_SKIP_NO .* shells=3 max=2 %-> swerve") ~= nil) end
end

-- 4. shells that miss (5 tiles to the side) do not count.
do
  local took = run({ shell(1280), shell(1300), shell(-1280) }, true, 0)
  check("4 missing shells do not count", took == true, took)
end

-- 5. knob off.
do
  local took, state = run({}, false, 2)
  check("5 off: no skip", took == false, took)
  check("5 off: goal untouched", state.goal.kind == "attack_pill" and state.goal.substate == "charge")
end

-- 6. max = 0.
do
  local took = run({ shell(0) }, true, 0)
  check("6 max 0, one shell: no skip", took == false, took)
  local took2 = run({}, true, 0)
  check("6 max 0, no shell: skip", took2 == true, took2)
end

-- 7. call sites.
do
  for _, site in ipairs({ "charge", "shoot_pill_ppt", "engage" }) do
    local pat = 'kill_swerve_skip(goal, state, world, info, now, "' .. site .. '")'
    check("7 kill entry calls it: " .. site, SRC:find(pat, 1, true) ~= nil)
  end
  local _, n = SRC:gsub("if kill_swerve_skip%(", "")
  check("7 exactly three call sites", n == 3, n)
end

-- 8. presets.
C.SWERVE_KILL_SKIP, C.SWERVE_KILL_SKIP_MAX_SHELLS = DEF_ON, DEF_MAX
check("8 default on", DEF_ON == true, DEF_ON)
check("8 default max 2", DEF_MAX == 2, DEF_MAX)
check("8 keel off", C.PRESETS.keel.SWERVE_KILL_SKIP == false)
check("8 mast off", C.PRESETS.mast.SWERVE_KILL_SKIP == false)

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
