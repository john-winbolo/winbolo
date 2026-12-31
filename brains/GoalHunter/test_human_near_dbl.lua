-- HUMAN_NEAR_KEEP_FREE_DBL: a double take that builds nothing keeps its plan
-- near a human team-mate (attack.hn_free_dbl, attack.hn_dbl_check).
-- Run: luajit test_human_near_dbl.lua (from brains/GoalHunter)
package.path = "./?.lua;" .. package.path
local C = require("constants")
local A = require("attack")
local D = require("pt2_dbl")

local pass, fail = 0, 0
local function check(name, ok, got)
  if ok then pass = pass + 1
  else fail = fail + 1; print("  FAIL " .. name .. "   (got " .. tostring(got) .. ")") end
end

-- The double take cache answers what each case needs.
local entry, qual, last
D.peek = function() return entry end
D.qualifies = function(e) if e and qual then return true end return false, e and "unsafe" or "none" end
D.last_q = function() return last end

local function ask(o)
  o = o or {}
  entry, qual, last = o.entry, o.qual ~= false, o.last
  local goal = { _is_ppt = o.ppt ~= false, target_id = 4, _blitz = o.blitz }
  local state = { tick = 100, is_pill_suicider = o.suicider, _human_decoy = o.decoy }
  local human = 5
  if o.human == false then human = nil end
  return A.hn_free_dbl(state, goal, {}, {}, human)
end
local function E(walls, pills) return { ids = { 5, 4 }, walls = walls, pills = pills, tick = 90 } end

check("on by default", C.HUMAN_NEAR_KEEP_FREE_DBL == true)
check("off in keel", C.PRESETS.keel.HUMAN_NEAR_KEEP_FREE_DBL == false)
check("off in mast", C.PRESETS.mast.HUMAN_NEAR_KEEP_FREE_DBL == false)
check("safe double with nothing to build is kept", ask{ entry = E(0, 0) } == true)
check("a double that needs a wall is not", ask{ entry = E(1, 0) } == false)
check("a double that places a pill is not", ask{ entry = E(0, 1) } == false)
check("a double that does not qualify is not", ask{ entry = E(0, 0), qual = false } == false)
check("no entry is not", ask{} == false)
check("no fresh entry, last answer yes: kept", ask{ last = "5-4" } == true)
check("a fresh no beats an old yes", ask{ entry = E(0, 0), qual = false, last = "5-4" } == false)
check("a fresh wall beats an old yes", ask{ entry = E(2, 0), last = "5-4" } == false)
check("no double take in a blitz", ask{ entry = E(0, 0), blitz = true } == false)
check("not a protected take", ask{ entry = E(0, 0), ppt = false } == false)
check("not a suicider", ask{ entry = E(0, 0), suicider = true } == false)
check("no human near: rule not used", ask{ entry = E(0, 0), human = false } == false)
check("ally decoy on the pill: kept", ask{ entry = E(0, 0), human = false, decoy = { tid = 4 } } == true)
C.HUMAN_NEAR_KEEP_FREE_DBL = false
check("knob off", ask{ entry = E(0, 0) } == false)
C.HUMAN_NEAR_KEEP_FREE_DBL = true

local function plan(kills, builds, flag)
  local pots = {}
  for i = 1, builds do pots[i] = {} end
  local goal = { _hn_dbl = flag, _is_ppt = true, target_id = 4, _pt2 = { kills = kills } }
  local scan = { pt2 = true, best = { best_aim_idx = 1, aims = { { potential_blockers = pots } } } }
  return A.hn_dbl_check({ tick = 100 }, goal, scan), goal
end
local dropped, g = plan(2, 0, true)
check("a two-kill plan with no build stays", not dropped and g._is_ppt and g._pt2 ~= nil)
dropped, g = plan(2, 1, true)
check("a plan that builds is dropped", dropped and not g._is_ppt and g._pt2 == nil and not g._hn_dbl)
dropped = plan(1, 0, true)
check("a one-kill plan is dropped", dropped)
dropped, g = plan(1, 2, nil)
check("other takes are not touched", not dropped and g._is_ppt and g._pt2 ~= nil)
check("the wall skip near a decoy does not fire on such a take",
      A.hd_no_blockers({ _human_decoy = { tid = 4 } }, { target_id = 4, _hn_dbl = true }) == false)

print(string.format("%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
