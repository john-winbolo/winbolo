-- =========================================================================
-- test_force_goal.lua -- standalone unit tests (2026-12-10) for
-- force_goal.lua (C.TEST_FORCE_GOAL, the scenario-only goal pin):
--   * the knob is "" by default and no preset sets it
--   * parse takes attack_pill:<mx>:<my> and <mx>,<my>, and capture_pill the
--     same way, nothing else
--   * pick: off = nil; hostile or neutral alive = attack_pill; dead =
--     capture_pill; ours or gone = nil; the live goal table is kept
--   * lock: puts a replaced goal back as attack_pill / plan_position, keeps
--     a goal that already matches, follows the pill by id after it moves
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_force_goal.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C   = require("constants")
local TFG = require("force_goal")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

print("knob")
check("off by default", C.TEST_FORCE_GOAL == "")
local set_in = nil
for name, p in pairs(C.PRESETS) do
  if type(p) == "table" and p.TEST_FORCE_GOAL ~= nil then set_in = name end
end
check("no preset sets it", set_in == nil, set_in)
check("release off by default", C.TEST_FORCE_GOAL_RELEASE == false)
set_in = nil
for name, p in pairs(C.PRESETS) do
  if type(p) == "table" and p.TEST_FORCE_GOAL_RELEASE ~= nil then set_in = name end
end
check("no preset sets release", set_in == nil, set_in)

print("parse")
local k, x, y = TFG.parse("attack_pill:122:131")
check("colon form", k == "attack_pill" and x == 122 and y == 131)
k, x, y = TFG.parse("attack_pill:122,131")
check("comma form", k == "attack_pill" and x == 122 and y == 131)
k, x, y = TFG.parse("capture_pill:118:131")
check("capture_pill taken", k == "capture_pill" and x == 118 and y == 131)
check("other kind refused", TFG.parse("defend_pill:1:2") == nil)
check("junk refused", TFG.parse("attack_pill:a:2") == nil)
check("non-string refused", TFG.parse(nil) == nil)

local function mkworld(owner, hp, mx, my)
  return { pills = { [13] = { mx = mx or 122, my = my or 131, owner = owner, health = hp },
                     [10] = { mx = 121, my = 132, owner = "hostile", health = 8 } } }
end
local function mkstate()
  return { tick = 100, goal = { kind = "defend_pill", mx = 122, my = 131 },
           pf = { status = "done" } }
end

print("pick")
C.TEST_FORCE_GOAL = ""
check("off = nil", TFG.pick(mkstate(), mkworld("hostile", 15), {}, true) == nil)
C.TEST_FORCE_GOAL = "attack_pill:122:131"
local st = mkstate()
local g = TFG.pick(st, mkworld("hostile", 15), {}, true)
check("hostile alive = attack_pill", g and g.kind == "attack_pill" and g.mx == 122 and g.my == 131
      and g.target_id == 13, g and g.kind)
check("neutral alive = attack_pill", (TFG.pick(mkstate(), mkworld("neutral", 15), {}, true) or {}).kind == "attack_pill")
g = TFG.pick(mkstate(), mkworld("hostile", 0), {}, true)
check("dead = capture_pill", g and g.kind == "capture_pill", g and g.kind)
check("ours = nil", TFG.pick(mkstate(), mkworld("friendly", 15), {}, true) == nil)
check("allied (in a tank) = nil", TFG.pick(mkstate(), mkworld("allied", 15), {}, true) == nil)
check("no pill on the square = nil", TFG.pick(mkstate(), { pills = {} }, {}, true) == nil)
st = mkstate()
st.goal = { kind = "attack_pill", mx = 122, my = 131, substate = "shoot_pill" }
check("live goal table kept", TFG.pick(st, mkworld("hostile", 9), {}, true) == st.goal)

print("lock")
st = mkstate()
check("replaces defend_pill", TFG.lock(st, mkworld("hostile", 15), {}, 200) == true)
check("now attack_pill plan_position", st.goal.kind == "attack_pill" and st.goal.substate == "plan_position",
      st.goal.substate)
check("goal_set_tick stamped", st.goal_set_tick == 200)
check("pf reset", st.pf.status == "idle")
st.goal.substate = "shoot_pill"
check("matching goal kept", TFG.lock(st, mkworld("hostile", 15), {}, 201) == false
      and st.goal.substate == "shoot_pill")
st.goal = { kind = "none", mx = 0, my = 0 }
check("cleared goal put back", TFG.lock(st, mkworld("hostile", 15), {}, 202) == true
      and st.goal.kind == "attack_pill")
st.goal = { kind = "refuel_at_base", mx = 5, my = 5 }
TFG.lock(st, mkworld("hostile", 0), {}, 203)
check("dead pill: lock to capture_pill", st.goal.kind == "capture_pill", st.goal.kind)
st.goal = { kind = "place_pill_strategic", mx = 5, my = 5 }
check("pill ours: no lock", TFG.lock(st, mkworld("friendly", 15), {}, 204) == false
      and st.goal.kind == "place_pill_strategic")
-- The pill was found by square at first; after a move it is followed by id.
TFG.lock(st, mkworld("hostile", 15, 140, 90), {}, 205)
check("followed by id after a move", st.goal.kind == "attack_pill" and st.goal.mx == 140 and st.goal.my == 90,
      st.goal.mx)
C.TEST_FORCE_GOAL = "bogus"
st = mkstate()
check("bad spec = no lock", TFG.lock(st, mkworld("hostile", 15), {}, 206) == false)
C.TEST_FORCE_GOAL = ""

-- TEST_FORCE_GOAL_RELEASE: the pin lets go for good at aim or shoot_pill
-- of the pinned take (refit_blockorder_on, Dec 20).
print("release")
C.TEST_FORCE_GOAL = "attack_pill:122:131"
st = mkstate()
st.goal = { kind = "attack_pill", mx = 122, my = 131, substate = "aim" }
check("release off: aim keeps the pin", TFG.pick(st, mkworld("hostile", 9), {}, true) == st.goal
      and not st._test_pins_released)
C.TEST_FORCE_GOAL_RELEASE = true
st = mkstate()
st.goal = { kind = "attack_pill", mx = 122, my = 131, substate = "build_walls" }
check("release on: build_walls still pinned", TFG.pick(st, mkworld("hostile", 9), {}, true) == st.goal
      and not st._test_pins_released)
st.goal = { kind = "attack_pill", mx = 140, my = 90, substate = "aim" }
check("release on: aim on another pill keeps the pin",
      (TFG.pick(st, mkworld("hostile", 9), {}, true) or {}).mx == 122 and not st._test_pins_released)
st.goal = { kind = "attack_pill", mx = 122, my = 131, substate = "aim" }
check("release on: aim lets go", TFG.pick(st, mkworld("hostile", 9), {}, true) == nil
      and st._test_pins_released == true)
st.goal = { kind = "defend_pill", mx = 5, my = 5 }
check("released: dead pill no capture lock", TFG.lock(st, mkworld("hostile", 0), {}, 210) == false
      and st.goal.kind == "defend_pill")
check("released: pick stays nil", TFG.pick(st, mkworld("hostile", 15), {}, true) == nil)
-- A double take on its chain partner: shoot_pill lets go too.
st = mkstate()
st.goal = { kind = "attack_pill", mx = 121, my = 132, substate = "shoot_pill", _pt2 = { ids = { 10, 13 } } }
check("release on: chain shoot_pill lets go", TFG.lock(st, mkworld("hostile", 9), {}, 211) == false
      and st._test_pins_released == true)
check("released: chain pill dead, no capture", TFG.pick(st, mkworld("hostile", 0), {}, true) == nil)
C.TEST_FORCE_GOAL_RELEASE = false
C.TEST_FORCE_GOAL = ""

-- TEST_GOAL_SAY: off = nothing; on = each goal change queued and said.
st = { player_number = 1, goal = { kind = "attack_pill", target_id = 13 } }
local m, d = TFG.say_goal(st, 300, nil, 0)
check("goal say off: no line", m == nil and st._tgs == nil)
C.TEST_GOAL_SAY = 0x0D        -- p0, p2, p3; we are p1
m, d = TFG.say_goal(st, 301, nil, 0)
check("goal say: first goal told", m == "goalsay 301:attack_pill:13", m)
check("goal say: to the mask less our own bit", d == 0x0D, d)
m = TFG.say_goal(st, 302, nil, 0)
check("goal say: same goal not told again", m == nil, m)
st.goal = { kind = "defend_pill", target_id = 13 }
m = TFG.say_goal(st, 303, "busy", 7)
check("goal say: waits while the think has a message", m == "busy")
st.goal = nil
m = TFG.say_goal(st, 304, nil, 0)
check("goal say: queued changes in one line", m == "goalsay 303:defend_pill:13 304:none:-1", m)
check("goal say: goal untouched", st.goal == nil)
C.TEST_GOAL_SAY = 0x02        -- only our own bit: off
st.goal = { kind = "flee_to_base", target_id = 3 }
check("goal say: own bit only = off", TFG.say_goal(st, 305, nil, 0) == nil)
C.TEST_GOAL_SAY = 0

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
