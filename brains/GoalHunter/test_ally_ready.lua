-- ALLY_READY_SKIP_WALLS: an ally near the pill and facing it is ready, and the
-- protected take drops its walls (ally_ready.lua).
-- Run: luajit test_ally_ready.lua (from brains/GoalHunter)
package.path = "./?.lua;" .. package.path
local C = require("constants")
_G.OBJECT_TANK = _G.OBJECT_TANK or 0
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 1
local ally_state = require("ally_state")
local U = require("util")
local PC = require("pill_cover")
local R = require("ally_ready")

local pass, fail = 0, 0
local function check(name, ok, got)
  if ok then pass = pass + 1
  else fail = fail + 1; print("  FAIL " .. name .. "   (got " .. tostring(got) .. ")") end
end

local keys = {}
ally_state.get_key = function(pn, k) return keys[k] or "" end
local wall = false
U.ttype = function() return wall and C.T_BUILDING or -1 end
PC.square_walls = function() return 0 end

local PILL = { mx = 100, my = 100, health = 15 }
local world = { pills = { [4] = PILL } }
-- An allied human (player 3) dx,dy squares from the pill centre.
local function ally(dx, dy, frame, o)
  o = o or {}
  return { type = OBJECT_TANK, idnum = 3, info = o.hostile and OBJECT_HOSTILE or 0,
           x = (100.5 + dx) * 256, y = (100.5 + dy) * 256, direction = frame }
end
local function info(ob, bot) return { player_number = 0, allies = 9, player_bots = bot and 9 or 1, objects = { ob } } end
local function run(state, i, t0, t1) for t = t0, t1 do R.update(state, world, i, t) end end
local function fresh() return { goal = { kind = "attack_pill", target_id = 4, _is_ppt = true, substate = "build_walls" } } end
local function after(ob, n, bot)
  local s = fresh(); run(s, info(ob, bot), 1, 1 + (n or 50)); return R.ready(s, 4), s
end

check("on by default", C.ALLY_READY_SKIP_WALLS == true)
check("off in keel", C.PRESETS.keel.ALLY_READY_SKIP_WALLS == false)
check("off in mast", C.PRESETS.mast.ALLY_READY_SKIP_WALLS == false)

-- frame 0 = north, 4 = east, 8 = south, 12 = west
check("south of the pill, facing north", after(ally(0, 8, 0)) == 3)
check("north, facing south", after(ally(0, -8, 8)) == 3)
check("west, facing east", after(ally(-8, 0, 4)) == 3)
check("east, facing west", after(ally(8, 0, 12)) == 3)
check("on a boat counts too", after(ally(8, 0, 28)) == 3)
check("one step off (22.5 deg)", after(ally(8, 0, 13)) == 3)
check("two steps off (45 deg) is not", after(ally(8, 0, 14)) == nil)
check("facing away is not", after(ally(8, 0, 4)) == nil)
check("a dead tank's frame is not", after(ally(8, 0, 255)) == nil)
check("9.9 squares", after(ally(9.9, 0, 12)) == 3)
check("10.1 squares is not", after(ally(10.1, 0, 12)) == nil)
check("8,7 is 10.6 squares: not", after(ally(8, 7, 14)) == nil)
check("under one second is not", after(ally(8, 0, 12), 49) == nil)
check("an enemy is not", after(ally(8, 0, 12, { hostile = true })) == nil)

keys = {}
check("ally bot with another goal is not", after(ally(8, 0, 12), 50, true) == nil)
keys = { goal = "attack_pill", target = "5" }
check("ally bot on another pill is not", after(ally(8, 0, 12), 50, true) == nil)
keys = { goal = "attack_pill", target = "4" }
check("ally bot on this pill is not either: humans only", after(ally(8, 0, 12), 50, true) == nil)

-- A short turn away keeps it; a long one ends it.
local _, s = after(ally(8, 0, 12))
run(s, info(ally(8, 0, 4)), 52, 100)
check("49 ticks away: still ready", R.ready(s, 4) == 3)
run(s, info(ally(8, 0, 4)), 101, 101)
check("50 ticks away: not ready", R.ready(s, 4) == nil)
s = fresh(); run(s, info(ally(8, 0, 12)), 1, 40); run(s, info(ally(8, 0, 4)), 41, 41)
run(s, info(ally(8, 0, 12)), 42, 90)
check("a break before one second starts again", R.ready(s, 4) == nil)
_, s = after(ally(8, 0, 12))
s.goal = { kind = "refuel" }; run(s, info(ally(8, 0, 12)), 52, 52)
check("another goal clears it", s._ally_ready == nil)

-- What the take does.
_, s = after(ally(8, 0, 12))
s.goal._wall_build_list = { { mx = 1, my = 1 }, { mx = 2, my = 2 } }
check("goes", R.go(s, s.goal, world, 51, "t") == true and s.goal.substate == "aim")
check("no blocker up: plain charge", s.goal._is_ppt == false and s.goal.wall_shield == false)
check("ally still there: not lost", R.lost(s, s.goal, 52) == false)
s._ally_ready = nil
check("ally gone: back to the walls", R.lost(s, s.goal, 60) == true and s.goal.substate == "approach"
      and s.goal._is_ppt == true and s.goal._wall_build_list == nil and s.goal._ally_ready_go == nil)
_, s = after(ally(8, 0, 12)); s.goal._wall_build_list = { { mx = 1, my = 1 } }; wall = true
check("a blocker up: fire from cover", R.go(s, s.goal, world, 51, "t") and s.goal._is_ppt == true)
s._ally_ready = nil
check("from cover: stays in aim", R.lost(s, s.goal, 60) == false and s.goal.substate == "aim")
wall = false
_, s = after(ally(8, 0, 12)); s.goal._is_ppt = false
check("not a protected take: nothing", R.go(s, s.goal, world, 51, "t") == false)
_, s = after(ally(8, 0, 12), 50, true); s.goal._blitz = true
check("blitz, ally bot: blitz rules keep it", R.go(s, s.goal, world, 51, "t") == false)
_, s = after(ally(8, 0, 12)); s.goal._blitz = true; s.squad_role = "c"
check("blitz, human ready: go, and GO is sent", R.go(s, s.goal, world, 51, "t") and s.squad_blitz_go == true and s.goal._blitz == false)
-- The three rules past the walls: full speed in, no tree trips, stay.
for _, k in ipairs({ "ALLY_READY_FAST_IN", "ALLY_READY_NO_FARM", "ALLY_READY_HOLD_LGM" }) do
  check(k .. " on by default", C[k] == true)
  check(k .. " off in keel", C.PRESETS.keel[k] == false)
  check(k .. " off in mast", C.PRESETS.mast[k] == false)
end
local _, lone = after(ally(8, 0, 4))      -- the ally faces away: not ready
_, s = after(ally(8, 0, 12))
check("fast in with a ready ally", R.fast_in(s) == true)
check("no fast in alone", not R.fast_in(lone))
local lane = 0                            -- trees on the line; nil = no shot
local function aim(ox, oy) if not lane then return nil end return 2, ox + 500, oy, lane end
local function stop() return 11, 12 end
local far, from = false, nil
local function reach(ox) from = ox; return not far end
local function here(st) return (R.fire_from_here(st, st.goal, world, {}, 100, 100, aim, stop, reach)) end
check("a clear shot: fire from here", here(s) == 2)
check("alone: no", here(lone) == nil)
check("tested from a little farther back", from == 11 - 12)
far = true; check("the shell falls short: no", here(s) == nil); far = false
lane = 1; check("a tree on the line: no", here(s) == nil)
lane = nil; check("a blocked line: no", here(s) == nil)
s.goal.substate = "approach"
check("no tree trip on the approach", R.no_farm(s, world, 60) == true)
s.goal.substate = "in_range_position"; lone.goal.substate = "in_range_position"
check("no tree trip on the last stretch", R.no_farm(s, world, 60) == true)
check("alone the trip goes", R.no_farm(lone, world, 60) == false)
s._ally_ready = nil
check("ally turned away: still no trip", R.no_farm(s, world, 61) == true)
PILL.health = 0; check("pill dead: trips again", R.no_farm(s, world, 62) == false); PILL.health = 15
s.goal = { kind = "capture_pill", target_id = 4 }
check("take over: trips again", R.no_farm(s, world, 63) == false)
_, s = after(ally(8, 0, 12))
check("enemy builder near: stay", R.hold_lgm(s, s.goal, 60, 98, 103) == true)
check("alone: leave", R.hold_lgm(lone, lone.goal, 60, 98, 103) == false)
C.ALLY_READY_HOLD_LGM = false; check("hold knob off", R.hold_lgm(s, s.goal, 60, 98, 103) == false); C.ALLY_READY_HOLD_LGM = true
C.ALLY_READY_FAST_IN = false; check("fast knob off", not R.fast_in(s)); C.ALLY_READY_FAST_IN = true
-- The ally ended the gathering early and is gone before the walls.
local function cut(st, have)
  st.goal.substate, st.goal._gather_start = "gather_trees", 7
  R.gather_cut(st.goal, have, 6); st.goal.substate, st.goal._gather_start = "approach", nil
end
_, s = after(ally(8, 0, 12)); cut(s, 2)
check("ally still ready: go on", R.regather(s, s.goal, 2, 60) == false and s.goal.substate == "approach")
s._ally_ready = nil
check("ally gone: gather again", R.regather(s, s.goal, 2, 61) == true and s.goal.substate == "gather_trees")
check("same need, same start", s.goal._trees_for_walls == 6 and s.goal._gather_start == 7)
s = fresh(); cut(s, 6); check("trees were enough: nothing kept", s.goal._ally_cut == nil)
s = fresh(); cut(s, 2); check("trees came in on the way: go on", R.regather(s, s.goal, 6, 61) == false and s.goal._ally_cut == nil)
s = fresh(); cut(s, 2); s.goal.substate = "aim"; check("past the approach: no", R.regather(s, s.goal, 2, 61) == false)
s = fresh(); cut(s, 2); s.goal._charge_now = true; check("charge now: no", R.regather(s, s.goal, 2, 61) == false)
C.ALLY_READY_SKIP_WALLS = false
check("knob off", after(ally(8, 0, 12)) == nil)

print(string.format("test_ally_ready: %d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
