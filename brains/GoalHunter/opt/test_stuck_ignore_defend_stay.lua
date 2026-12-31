-- =========================================================================
-- test_stuck_ignore_defend_stay.lua -- standalone unit tests (2026-12-14)
-- for C.STUCK_IGNORE_DEFEND_STAY (goals.lua M.defend_stay_holding, read by
-- the stuck check in init.lua as "intentionally stationary").
--
-- hvm11 g02 p1 t=82065: the tank held its defend_pill here_safe stay spot
-- (131,139), 6.7 tiles from our dead pill #9.  The stuck check counted the
-- hold as a wedge: STUCK_BLOCK blacklisted #9 and cleared the defend.
-- Rule (HELM): a defend_pill tank on the stay spot that the previous think
-- picked is holding on purpose.  Anything else: unchanged.
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_stuck_ignore_defend_stay.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

_G.print2 = _G.print2 or function() end
package.loaded["print2"] = package.loaded["print2"] or _G.print2
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end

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

-- g02 layout: dead pill #9 at (125,142), stay spot = tank square (131,139).
local NOW = 82065
local function goal(over)
  local g = { kind = "defend_pill", mx = 125, my = 142, target_id = 9,
              dead_pill = true,
              _stay_mx = 131, _stay_my = 139, _stay_tick = NOW - 1 }
  for k, v in pairs(over or {}) do g[k] = v end
  return g
end
local H = G.defend_stay_holding

print("a) knob default")
check("HELM default is true", C.STUCK_IGNORE_DEFEND_STAY == true, C.STUCK_IGNORE_DEFEND_STAY)
check("MAST preset is false", C.PRESETS.mast.STUCK_IGNORE_DEFEND_STAY == false,
      C.PRESETS.mast.STUCK_IGNORE_DEFEND_STAY)
check("KEEL preset is false", C.PRESETS.keel.STUCK_IGNORE_DEFEND_STAY == false,
      C.PRESETS.keel.STUCK_IGNORE_DEFEND_STAY)

print("b) g02: on the stay spot, picked last think -> holding")
check("g02 hold counts as on purpose", H(goal(), NOW, 131, 139) == true)

print("c) not holding -> the stuck check stays as it was")
check("off the spot (tank wedged on the way)", H(goal(), NOW, 130, 139) == false)
check("stay spot stale (2 thinks ago)", H(goal({ _stay_tick = NOW - 2 }), NOW, 131, 139) == false)
check("no stay spot (nav = pill square)",
      H(goal({ _stay_mx = false, _stay_my = false, _stay_tick = nil }), NOW, 131, 139) == false)
check("other goal kind on the same square",
      H(goal({ kind = "capture_pill" }), NOW, 131, 139) == false)
check("no goal", H(nil, NOW, 131, 139) == false)

print("d) knob off (KEEL / MAST) -> never holding")
C.STUCK_IGNORE_DEFEND_STAY = false
check("g02 hold with knob off", H(goal(), NOW, 131, 139) == false)
C.STUCK_IGNORE_DEFEND_STAY = true

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
