-- =========================================================================
-- test_swerve_deep_water_side.lua — standalone unit tests (2026-12-14) for
-- C.SWERVE_DEEP_WATER_SIDE (attack.lua swerve_side_scores / enter_swerve).
-- The case: arena g02p4_take_on, bot0 brain t=595. p0 at (110,137) shoots
-- enemy pill #4 at (116,142) on Oil Rig Corners. Deep sea lies south-west
-- of the tank (x <= 106, and y >= 140 for x <= 110); the north-east is open
-- road. The swerve went LEFT (south-west), toward the water.
--   1. knob on: the LEFT side's swerve path is near deep water (deep < 0),
--      the RIGHT side's is not; enter_swerve with an aim-lock pick of LEFT
--      cached swerves RIGHT.
--   2. knob off: the cached LEFT pick stays (the bug).
--   3. knob off: the old check samples past the pill, not beside the tank.
--   4. no water: both sides 0, the pick is the cover pick (LEFT on a tie).
--   5. water to the north-east instead: the pick is LEFT.
--   6. the repair-side hazard flags follow the new deep-water result.
--   7. presets: KEEL and MAST false, default true.
-- No engine: terrain is a stub.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_swerve_deep_water_side.lua
-- Against the stripped production copies, run it from opt/:
--   cd opt && <luajit> ../test_swerve_deep_water_side.lua
-- (the print2 lines are stripped there, so the log checks are skipped).
-- =========================================================================

package.path = "./?.lua;" .. package.path

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end },
  { __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })

if not math.atan2 then math.atan2 = function(y, x) return math.atan(y, x) end end

_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.BUILDMODE_FARM, _G.BUILDMODE_PBOX = 1, 3

local C  = require("constants")
local U  = require("util")
local QR = require("quick_repair")
local A  = require("attack")

local DEF = C.SWERVE_DEEP_WATER_SIDE

local HAS_LOGS
do
  local f = io.open("attack.lua", "r")
  local src = f and f:read("*a") or ""
  if f then f:close() end
  HAS_LOGS = src:find("SWERVE_SIDE_SCORES", 1, true) ~= nil
end

-- Terrain. "g02p4": the Oil Rig Corners shore by the take (from the
-- arena's btr at engine tick 1190): deep sea at x <= 106, and south of the
-- road at (107..110, >= 140), (111, >= 141), (112, >= 142), and y >= 146.
-- "none": road everywhere. "ne": deep sea north-east of the tank instead
-- (x >= 112 and y <= 135).
local MAP = "g02p4"
U.ttype = function(mx, my)
  if MAP == "g02p4" then
    if mx <= 106 or my >= 146
       or (my >= 140 and mx <= 110) or (my >= 141 and mx <= 111)
       or (my >= 142 and mx <= 112) then
      return C.T_DEEPSEA
    end
  elseif MAP == "ne" then
    if mx >= 112 and my <= 135 then return C.T_DEEPSEA end
  end
  return C.T_ROAD
end
U.ttype_peek = U.ttype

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

-- Fixture: tank (110,137), enemy target pill #4 (116,142), our pill #2
-- (115,142) beside it (the cover line's +3).
local TMX, TMY, PMX, PMY = 110, 137, 116, 142
local function mk()
  local p4 = { mx = PMX, my = PMY, health = 4, owner = "hostile", anger = 0 }
  local p2 = { mx = 115, my = 142, health = 15, owner = "friendly", anger = 0 }
  local world = { pills = { [4] = p4, [2] = p2 }, pill_at = {}, bases = {}, base_at = {} }
  world.pill_at[PMY * 256 + PMX] = { { pill = p4, id = 4 } }
  world.pill_at[142 * 256 + 115] = { { pill = p2, id = 2 } }
  local state = { player_number = 0, tick = 595,
                  goal = { kind = "attack_pill", mx = PMX, my = PMY, target_id = 4,
                           substate = "shoot_pill" } }
  local info = { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128, armour = 40,
                 trees = 14, player_number = 0, man_status = C.LGM_INTANK }
  return state, world, info
end
-- enter_swerve with the aim-lock pick cached as `cached` (1 = LEFT).
local function swerve(cached)
  local state, world, info = mk()
  local goal = state.goal
  goal._best_swerve_dir = cached
  for i = #LOG, 1, -1 do LOG[i] = nil end
  _G.BRAIN_DEBUG_MODE = true
  A.enter_swerve(goal, world, state, info, PMX, PMY, "defensive")
  _G.BRAIN_DEBUG_MODE = nil
  return goal._swerve_dir, goal
end
local function reset(map, knob)
  MAP = map
  C.SWERVE_DEEP_WATER_SIDE = knob
  -- The repair-side rule is its own test (test_qr_repair_side.lua); here no
  -- blocker is damaged, so it would keep the cover pick anyway.
  C.SWERVE_AVOID_REPAIR_SIDE = false
end
local function scores()
  local _, world = mk()
  return QR.side_scores(world, PMX, PMY, TMX, TMY, false)
end

print("1. knob on, g02p4 shore")
do
  reset("g02p4", true)
  local sc = scores()
  check("LEFT path near deep water", sc.left_deep < 0, sc.left_deep)
  check("RIGHT path clear of deep water", sc.right_deep == 0, sc.right_deep)
  check("RIGHT scores higher", sc.right_cover > sc.left_cover,
        sc.left_cover .. " vs " .. sc.right_cover)
  check("left_hazard set, right_hazard not", sc.left_hazard and not sc.right_hazard,
        tostring(sc.left_hazard) .. "/" .. tostring(sc.right_hazard))
  local d = swerve(1)
  check("aim-lock pick LEFT cached -> swerve RIGHT", d == -1, d)
  check("SWERVE_SIDE_SCORES logged pick=R deep_rule=path", not HAS_LOGS
        or (logged("SWERVE_SIDE_SCORES") or ""):find("pick=R from=%(110,137%) deep_rule=path"),
        logged("SWERVE_SIDE_SCORES"))
  -- One square back (the tank drifted to (109,137) in the arena): still RIGHT.
  local _, world = mk()
  local sc2 = QR.side_scores(world, PMX, PMY, 109, 137, false)
  check("from (109,137) RIGHT still higher", sc2.right_cover > sc2.left_cover,
        sc2.left_cover .. " vs " .. sc2.right_cover)
end

print("2. knob off, g02p4 shore")
do
  reset("g02p4", false)
  local d = swerve(1)
  check("aim-lock pick LEFT kept (old rule)", d == 1, d)
  check("SWERVE_SIDE_SCORES logged deep_rule=old", not HAS_LOGS
        or (logged("SWERVE_SIDE_SCORES") or ""):find("deep_rule=old"),
        logged("SWERVE_SIDE_SCORES"))
end

print("3. knob off: the old check samples past the pill")
do
  reset("g02p4", false)
  -- Only the shore beside the tank is water: the old check sees none.
  MAP = "g02p4"
  local old_tt = U.ttype
  U.ttype = function(mx, my)
    if my >= 143 and mx >= 113 then return C.T_ROAD end   -- nothing past the pill
    return old_tt(mx, my)
  end
  local sc = scores()
  check("old check: no deep water on either side", sc.left_deep == 0 and sc.right_deep == 0,
        sc.left_deep .. "/" .. sc.right_deep)
  C.SWERVE_DEEP_WATER_SIDE = true
  sc = scores()
  check("new check: LEFT near deep water", sc.left_deep < 0 and sc.right_deep == 0,
        sc.left_deep .. "/" .. sc.right_deep)
  U.ttype = old_tt
end

print("4. knob on, no water")
do
  reset("none", true)
  local sc = scores()
  check("both deep 0", sc.left_deep == 0 and sc.right_deep == 0, sc.left_deep .. "/" .. sc.right_deep)
  check("LEFT has our pill's +3 cover", sc.left_cover == 3, sc.left_cover)
  local d = swerve(-1)
  check("fresh cover pick: LEFT (more cover)", d == 1, d)
end

print("5. knob on, water north-east")
do
  reset("ne", true)
  local sc = scores()
  check("RIGHT near deep water, LEFT not", sc.right_deep < 0 and sc.left_deep == 0,
        sc.left_deep .. "/" .. sc.right_deep)
  local d = swerve(-1)
  check("aim-lock pick RIGHT cached -> swerve LEFT", d == 1, d)
end

print("6. repair-side hazards follow the new check")
do
  reset("g02p4", true)
  local st, w, inf = mk()
  local hz = QR.side_hazards(w, inf, st.goal)
  check("side_hazards: left blocked, right open", hz and hz.left and not hz.right,
        hz and (tostring(hz.left) .. "/" .. tostring(hz.right)))
end

print("7. presets")
do
  check("default true", DEF == true, DEF)
  check("KEEL false", C.PRESETS.keel.SWERVE_DEEP_WATER_SIDE == false,
        C.PRESETS.keel.SWERVE_DEEP_WATER_SIDE)
  check("MAST false", C.PRESETS.mast.SWERVE_DEEP_WATER_SIDE == false,
        C.PRESETS.mast.SWERVE_DEEP_WATER_SIDE)
end

C.SWERVE_DEEP_WATER_SIDE = DEF
print(string.format("%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
