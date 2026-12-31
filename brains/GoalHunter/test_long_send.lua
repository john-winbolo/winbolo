-- =========================================================================
-- test_long_send.lua -- standalone unit tests for C.LONG_SEND (long_send.lua,
-- and builder_keepout's use of it). Run from this directory:
--   <luajit> test_long_send.lua
-- =========================================================================
package.path = "./?.lua;" .. package.path
package.loaded["print2"] = function() end
_G.print2 = function() end
_G.OBJECT_TANK, _G.OBJECT_SHOT, _G.OBJECT_HOSTILE = 0, 1, 1

local C   = require("constants")
C.DOSSIER_MOMENTUM = 0   -- an enemy with no record = the plain rule here
local A   = require("ally_state")
local BKO = require("builder_keepout")
local L   = require("long_send")
A.init()
local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print("  FAIL " .. name .. "   (got " .. tostring(got) .. ")") end
end
local function near(a, b) return math.abs(a - b) < 1e-9 end

check("on by default (HELM)", C.LONG_SEND == true)
C.LONG_SEND = false   -- the first checks are the knob-off ones
check("off in keel and mast", C.PRESETS.keel.LONG_SEND == false and C.PRESETS.mast.LONG_SEND == false)
local listed = false
for _, n in ipairs(require("pool_render").C_NAMES) do if n == "LONG_SEND" then listed = true end end
check("C_NAMES lists the knob", listed)

local T0, st = 10000, nil
-- a world of `a` friendly and `b` hostile live pills
local function world(a, b)
  local w = { pills = {} }
  for i = 0, a + b - 1 do w.pills[i] = { owner = i < a and "friendly" or "hostile", health = 15 } end
  return w
end
local function team(n, tick)
  st = { tick = tick or T0, player_number = 0, world = world(8, 2) }
  for pn = 1, 15 do A.set_info(pn, 0, {}) end
  for pn = 1, n do A.set_info(pn, T0, { goal = "explore" }) end
end
local inf = { player_bots = 0xffff }

-- knob off: the old values, whatever the team
team(12)
check("off: level 0", L.level(st) == 0)
check("off: keep-out 6", BKO.radius(inf, 14, st) == 6)
check("off: cover distance", L.cover_dist(st) == C.PLACE_COVERAGE_SEND_DIST)
C.LONG_SEND = true

for _, r in ipairs{ {0,0}, {1,0}, {2,0}, {5,.5}, {8,1}, {12,1} } do
  team(r[1]); check("level with " .. r[1] .. " allies", near(L.level(st), r[2]), L.level(st))
end

team(8)
local l, m = L.race(st, .5, 40)
check("full: the race refuses nothing", l == 1 and m == 0, l .. " " .. m)
check("full: keep-out 3", BKO.radius(inf, 14, st) == 3, BKO.radius(inf, 14, st))
check("full: place 8, covered 10", L.place_dist(st) == 8 and L.cover_dist(st) == 10)
team(5); l, m = L.race(st, .5, 40)
check("half: limit .75, margin 20", near(l, .75) and near(m, 20), l .. " " .. m)
l = L.race(st, .8, 0); check("the limit stops at 1", l == 1, l)
team(2); l, m = L.race(st, .5, 40)
check("few: no change", l == .5 and m == 40 and L.place_dist(st) == 0 and L.cover_dist(st) == 5)

-- who counts
team(8); for pn = 1, 3 do A.set_info(pn, T0, { goal = "explore", nol = "1" }) end
check("no builder: not counted", L.count(st, T0) == 5, L.count(st, T0))
team(8); st.tank_dead_at = { [1] = T0 + 1 }
check("dead tank: not counted", L.count(st, T0) == 7, L.count(st, T0))
team(8, T0 + (C.SQUAD_ALLY_MAX_AGE or 1750) + 1)
check("not heard for long: not counted", L.level(st) == 0, L.level(st))
team(8); st.player_number = 3
check("not counting ourselves", L.count(st, T0) == 7, L.count(st, T0))

-- with the dossier: his step first, then the level
C.DOSSIER_SNIPER = true
team(5); st._dossier = { en = { [14] = { step = 9 } }, sh = {} }
check("dossier step 9 at half: keep-out 8 - 1.5", BKO.radius(inf, 14, st) == 6.5, BKO.radius(inf, 14, st))

-- the pill share (the approved table: caution = 1 - level)
C.DOSSIER_SNIPER = false
for _, r in ipairs{ {8,4,6,0}, {8,5,5,.25}, {8,6,4,.5}, {8,7,3,.75}, {8,8,2,1}, {8,10,0,1}, {8,0,0,0},
                    {6,5,5,1/6}, {4,5,5,1/12}, {4,8,2,1/3}, {2,10,0,0}, {1,10,0,0} } do
  team(r[1]); st.world = world(r[2], r[3])
  check(string.format("%d allies, pills %d-%d", r[1], r[2], r[3]), near(L.level(st), r[4]), L.level(st))
end
team(8); st.world = world(5, 5); l, m = L.race(st, .5, 40)
check("8 allies, even pills: limit .625, margin 30", near(l, .625) and near(m, 30), l .. " " .. m)
team(8); for pn = 1, 7 do A.set_info(pn, T0, { goal = "explore", nol = "1" }) end
st.world = world(10, 0)
check("two builders alive on the team: full caution", L.level(st) == 0, L.level(st))
-- what counts as a pill
team(8); st.world = world(2, 2)
st.world.pills[4] = { owner = "allied", in_tank = true, health = 0 }
st.world.pills[5] = { owner = "friendly", in_tank = true, health = 0 }
st.world.pills[6] = { owner = "neutral", health = 15 }
st.world.pills[7] = { owner = "hostile", health = 0 }
st.world._pills_on_map = 0x1ff
local a, b = L.pills(st)
check("carried ours, neutral and dead nobody's, unknown theirs", a == 4 and b == 3, a .. "-" .. b)

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
