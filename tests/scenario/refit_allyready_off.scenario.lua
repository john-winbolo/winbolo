-- refit_allyready_off -- the bot builds on beside a ready ally.
-- REFIT pair refit_allyready_off / refit_allyready_on (2026-12-30), knob
-- ALLY_READY_SKIP_WALLS (brains/GoalHunter/ally_ready.lua).
--
-- Andrew, Dec 30 2026: "if an ally comes along and is triggering that ready
-- to attack ... it should skip the rest of its walls and engage".
--
-- THE FIELD is order_human_decoy's map with its wall and ponds turned to
-- grass. Pill #1 (106,106) belongs to an idle enemy in the far corner and has
-- 15 armour. p0 (HELM) starts 11 squares east of it with 40 trees and is held
-- on that pill, so it plans a protected take and builds walls.
-- p1 is the human (tests/brains/human_steps.lua, which only presses keys;
-- cfg=HUMAN_TEST_SEATS=2 makes p0 read seat 1 as a human). He waits 13
-- squares south of the pill, out of reach. When p0's builder has put up its
-- first wall he drives to 8 squares from the pill, facing it, waits 3
-- seconds, then shoots it. He takes 1 percent damage.
--
-- PASS (the script verdict), LATE = walls p0 builds later than 1.5 seconds
-- after the human stopped in place:
--   off (WANT bug): one or more late walls.
--   on  (WANT fix): no late wall, the pill dies, p0 is alive.
--
-- Clock: game.tick() counts 100 a second. Brain t is half of it.
--
-- GATE: ticks=6000 bots=0 ai=yesfull gametype=open seed=42

local TOKENS = "cfg=PILL_REPOSITION_ENABLED=false,cfg=HUMAN_TEST_SEATS=2,cfg=TEST_FORCE_GOAL=attack_pill:106:106,cfg=ALLY_READY_SKIP_WALLS=false"
local WANT   = "bug"
local TAG    = "ALLYREADY"

local PILL    = { n = 2, x = 106, y = 106 }   -- 1-based number
local P0      = { x = 117, y = 106, dir = 192 }
local HUMAN   = { x = 106, y = 119, dir = 0 }
local SPOT    = { x = 106, y = 114 }
local ENEMY   = { x = 152, y = 150 }
local LATE    = 150            -- engine ticks (1.5 s)
local RUN_END = 5000
local GRASS   = 7
local STEPS   = { s1 = "go:106.114 wait:150 kill:106.106" }
local PONDS   = { { 98, 98 }, { 154, 154 }, { 98, 154 }, { 154, 126 } }

local A, phase, frame = { walls = 0, late = 0 }, "setup", 0
local function rel(t) return t and tostring(t - A.start) or "-" end

function on_setup(g)
  for _, q in ipairs(PONDS) do g.set_tile(q[1], q[2], GRASS) end
  for x = 108, 110 do for y = 103, 105 do g.set_tile(x, y, GRASS) end end
end

function on_choose_start(g, p) return p + 1 end

function on_built(g, p, action, x, y, scripted)
  if scripted or p ~= 0 or phase ~= "run" then return end
  local t = g.tick()
  g.log(string.format("%s_BUILD +%s %s (%d,%d)", TAG, rel(t), tostring(action), x, y))
  if action ~= "building" then return end
  A.walls = A.walls + 1
  if A.spot and t - A.spot > LATE and not A.dead then A.late = A.late + 1 end
  if not A.sent then
    A.sent = t
    STEPS.go = "1"
    g.bot_init(1, STEPS)
  end
end

function on_tank_killed(g, p, killer, cause, scripted)
  if phase == "run" and p == 0 and not A.died then A.died = g.tick() end
end

function on_tick(g, tick)
  frame = frame + 1
  if frame == 2 then g.spawn_bot{ slot = 2, name = "enemy p2", brain = "idle", team = 2, start = 3 } end
  if frame == 4 then g.spawn_bot{ slot = 1, name = "Human p1", brain = "human_steps", team = 1, start = 2, init = STEPS } end
  if frame == 30 then
    g.teleport(2, ENEMY.x, ENEMY.y, 0)
    g.set_pill_owner(PILL.n, 2); g.set_pill_armour(PILL.n, 15)
    local u, err = g.spawn_bot{ slot = 0, name = "HELM p0", team = 1, start = 1, init = g.init_tokens(TOKENS) }
    if u == nil then g.log(TAG .. " spawn_bot(p0) failed: " .. tostring(err)) end
  end
  local m0, m1 = g.tank(0), g.tank(1)
  if phase == "setup" then
    if frame < 40 or not (m0 and m1 and g.tank(2)) then return end
    g.teleport(0, P0.x, P0.y, P0.dir); g.set_speed(0, 0)
    g.teleport(1, HUMAN.x, HUMAN.y, HUMAN.dir); g.set_speed(1, 0)
    g.set_stocks(0, { armour = 40, shells = 40, mines = 0, trees = 40 })
    g.set_stocks(1, { armour = 40, shells = 40, mines = 0, trees = 0 })
    g.set_modifiers(1, { taken = 1 })
    g.set_pill_armour(PILL.n, 15)
    A.start = tick
    g.log(string.format("%s_START t=%d want=%s", TAG, tick, WANT))
    phase = "run"
    return
  end
  if phase ~= "run" then return end
  if A.sent and not A.spot and m1 and m1.mx == SPOT.x and m1.my == SPOT.y then
    A.spot = tick
    g.log(string.format("%s_HUMAN_THERE +%s walls=%d", TAG, rel(tick), A.walls))
  end
  local pl = g.pill(PILL.n)
  if pl and pl.armour == 0 and not A.dead then
    A.dead = tick
    g.log(string.format("%s_PILL_DEAD +%s p0=(%s,%s) armour=%s", TAG, rel(tick),
      tostring(m0 and m0.mx), tostring(m0 and m0.my), tostring(m0 and m0.armour)))
  end
  if tick - A.start >= RUN_END or A.died or (A.dead and tick - A.dead >= 300) then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("walls=%d late=%d first=%s human=%s dead=%s p0_died=%s", A.walls, A.late,
    rel(A.sent), rel(A.spot), rel(A.dead), rel(A.died))
  if not A.spot then return false, "human never got there: " .. s end
  if WANT == "bug" then return A.late >= 1, s end
  return A.late == 0 and A.dead ~= nil and A.died == nil, s
end
