-- refit_allycommit_on -- the bot stays and shoots the pill with its human.
-- REFIT pair refit_allycommit_off / refit_allycommit_on (2026-12-30), knobs
-- ALLY_READY_FAST_IN, ALLY_READY_NO_FARM and ALLY_READY_HOLD_LGM
-- (brains/GoalHunter/ally_ready.lua).
--
-- Andrew's play game of Dec 30 2026 (Chew Toy 3, 2v2, viewer tick 61828):
-- p0 is the bot team-mate, p3 is the human. He ordered an attack on enemy
-- pill #7 (viewer #8) on (140,126) and shot it from (141,119).
--
-- THE BUG: p0 stood 7.9 squares from the pill with 26 shells and never fired.
-- It crept the last half square for 2.5 s, sent its builder for a tree across
-- the human's line, turned after him, and then left because an enemy builder
-- was near the pill.
--
-- THE MAP, maps/refit_allycommit_on.map (the pair's maps are the same file), is
-- the game's field at engine tick 61640 from the brainrec.btr (debug series
-- 20261230_220415, part 6).
--
-- THE STATE (engine 61640): every pill's square, owner and armour; every
-- base's owner and stock; every tank's square; p0's stocks. No pill anger is
-- set. p0 is a fresh HELM GoalHunter, learned goals on. The human's order is
-- played by cfg=TEST_FORCE_GOAL, which lets go when the take reaches its aim.
--
-- THE HUMAN p3 runs tests/brains/human_steps.lua, which only presses keys.
-- cfg=HUMAN_TEST_SEATS=8 makes p0 read seat 3 as a human. He stands on
-- (141,119), where Andrew shot from, faces the pill, and starts to shoot it as
-- p0 comes up. He is there from the start: a fresh p0 plans for 1 s, and would
-- send its builder out before he could count as ready.
-- He takes 1 percent damage, so a shell cannot end the run.
--
-- THE ENEMIES stand on their recorded squares. p1 has the idle brain. p2 runs
-- human_steps and sends its builder to (138,129), as Ghost Rider did. Both
-- take 1 percent damage: pill #8 (viewer #9) shoots at p2 as in the game.
--
-- PASS (the script verdict). A TRIP is p0's builder leaving the tank while
-- pill #7 lives.
--   off (WANT bug): p0 leaves the take, and the pill lives to the end.
--   on  (WANT fix): p0 fires 3 shells or more, makes no trip, and the pill
--       dies with p0 alive.
--
-- Clock: game.tick() counts 100 a second. Brain t is half of it.
--
-- GATE: ticks=7000 bots=0 ai=yesfull gametype=open seed=42

local TOKENS = "cfg=HUMAN_TEST_SEATS=8,cfg=TEST_FORCE_GOAL=attack_pill:140:126,cfg=TEST_FORCE_GOAL_RELEASE=true,cfg=ALLY_READY_FAST_IN=true,cfg=ALLY_READY_NO_FARM=true,cfg=ALLY_READY_HOLD_LGM=true"
local WANT   = "fix"          -- "bug" or "fix"
local TAG    = "ALLYCOMMIT"

local PILL    = 7             -- (140,126), p2's, 15 armour, as recorded
local RUN_END = 2000          -- engine ticks after the start (20 s)

local PILLS = {   -- o = owner seat
  [0] = { x = 129, y = 124, o = 0, a = 15 },
  [1] = { x = 123, y = 139, o = 0, a = 15 },
  [2] = { x = 112, y = 130, o = 0, a = 15 },
  [3] = { x = 117, y = 138, o = 3, a = 15 },
  [4] = { x = 139, y = 121, o = 0, a = 15 },
  [5] = { x = 128, y = 118, o = 3, a = 15 },
  [6] = { x = 136, y = 128, o = 1, a = 15 },
  [7] = { x = 140, y = 126, o = 2, a = 15 },
  [8] = { x = 136, y = 123, o = 3, a = 15 },
  [9] = { x = 123, y = 129, o = 0, a = 14 },
  [10] = { x = 124, y = 136, o = 3, a = 14 },
  [11] = { x = 120, y = 127, o = 3, a = 12 },
  [12] = { x = 125, y = 133, o = 1, a = 13 },
  [13] = { x = 129, y = 134, o = 2, a = 13 },
  [14] = { x = 136, y = 129, o = 2, a = 15 },
  [15] = { x = 116, y = 130, o = 0, a = 15 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 0, 66, 59, 56 },
  [1] = { 0, 28, 28, 28 },
  [2] = { 3, 90, 15, 89 },
  [3] = { 0, 9, 9, 9 },
  [4] = { 3, 38, 22, 22 },
  [5] = { 0, 29, 29, 29 },
  [6] = { 2, 90, 18, 90 },
  [7] = { 2, 66, 90, 90 },
  [8] = { 0, 90, 90, 90 },
  [9] = { 3, 90, 31, 74 },
  [10] = { 0, 90, 90, 90 },
  [11] = { 3, 90, 90, 90 },
  [12] = { 3, 90, 90, 90 },
  [13] = { 2, 72, 37, 90 },
  [14] = { 0, 55, 69, 90 },
  [15] = { 0, 37, 25, 28 },
}
local TANKS = {
  [0] = { x = 137, y = 117, dir = 118, team = 1 },
  [1] = { x = 141, y = 131, dir = 32,  team = 2 },
  [2] = { x = 137, y = 130, dir = 0,   team = 2 },
  [3] = { x = 141, y = 119, dir = 128, team = 1 },
}
local STOCKS = {
  [0] = { armour = 40, shells = 26, mines = 40, trees = 1 },
  [2] = { armour = 40, shells = 0,  mines = 0,  trees = 40 },
  [3] = { armour = 40, shells = 40, mines = 0,  trees = 0 },
}
local STEPS = { s1 = "wait:150", s2 = "kill:140.126" }
local STEPS2 = { s1 = "wait:180 build:138.129" }

local frame, phase, spawned, A = 0, "setup", {}, { shots = 0, trips = 0 }

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

function on_choose_start(g, p) return (p % 4) + 1 end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" and (n ~= 0 or phase ~= "run") then return false end
  return nil
end

function can_build(g, p, action, x, y, n)
  if p == 1 or p == 3 or phase ~= "run" then return false end
  return nil
end

function on_tank_killed(g, p, killer, cause, scripted)
  if phase ~= "run" or p ~= 0 or A.died then return end
  A.died = g.tick()
  g.log(string.format("%s_TANK_DIED +%s cause=%s", TAG, rel(g.tick()), tostring(cause)))
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if phase == "run" and p == 0 then
    g.log(string.format("%s_BUILDER_DIED +%s (%d,%d)", TAG, rel(g.tick()), mx, my))
  end
end

local function set_world(g)
  for i = 0, 15 do
    local s, n = PILLS[i], i + 1
    g.move_pill(n, s.x, s.y); g.set_pill_owner(n, s.o); g.set_pill_armour(n, s.a)
    local b = BASES[i]
    g.set_base_owner(n, b[1], true); g.set_base_stock(n, b[2], b[3], b[4])
  end
end

local function put(g, p)
  local s = TANKS[p]
  g.teleport(p, s.x, s.y, s.dir); g.set_speed(p, 0)
end

local function hold(g, p)
  local t, s = g.tank(p), TANKS[p]
  if t and not t.dead and (t.mx ~= s.x or t.my ~= s.y) then put(g, p) end
end

function on_tick(g, tick)
  frame = frame + 1
  if phase == "setup" then
    if frame == 2 then g.spawn_bot{ slot = 1, name = "enemy p1", brain = "idle", team = 2, start = 2 } end
    if frame == 4 then g.spawn_bot{ slot = 2, name = "enemy p2", brain = "human_steps", team = 2, start = 3, init = STEPS2 } end
    if not (g.tank(1) and g.tank(2)) then return end
    if frame >= 20 then hold(g, 1); hold(g, 2) end
    if frame == 30 then set_world(g) end
    if frame == 40 then
      g.spawn_bot{ slot = 3, name = "Human p3", brain = "human_steps", team = 1, start = 4, init = STEPS }
    end
    if frame == 44 then
      local u, err = g.spawn_bot{ slot = 0, name = "HELM p0", team = 1, start = 1, init = g.init_tokens(TOKENS) }
      if u == nil then g.log(TAG .. " spawn_bot(p0) failed: " .. tostring(err)) end
      phase = "wait_p0"
    end
    return
  end
  hold(g, 1); hold(g, 2)
  local m0, m3 = g.tank(0), g.tank(3)
  if phase == "wait_p0" then
    if m3 then hold(g, 3) end
    if not (m0 and m3) then return end
    set_world(g)
    for p = 0, 3 do put(g, p) end
    for p, s in pairs(STOCKS) do g.set_stocks(p, s) end
    for p = 1, 3 do g.set_modifiers(p, { taken = 1 }) end
    STEPS.go = "1"; g.bot_init(3, STEPS)
    STEPS2.go = "1"; g.bot_init(2, STEPS2)
    A.start, A.sh = tick, STOCKS[0].shells
    g.log(string.format("%s_START t=%d want=%s", TAG, tick, WANT))
    phase = "run"
    return
  end
  if phase ~= "run" or not m0 then return end
  local pl = g.pill(PILL + 1)
  local alive = pl and not pl.in_tank and pl.armour > 0
  if m0.shells < A.sh and alive then
    A.shots = A.shots + A.sh - m0.shells
    if not A.first then
      A.first = tick
      g.log(string.format("%s_FIRST_SHOT +%s p0=(%d,%d) pill=%d", TAG, rel(tick), m0.mx, m0.my, pl.armour))
    end
  end
  A.sh = m0.shells
  local b = g.builder(0)
  local out = b and b.state ~= "in_tank" and b.state ~= "parachuting"
  if out and not A.out and alive then
    A.trips = A.trips + 1
    g.log(string.format("%s_TRIP +%s p0=(%d,%d) builder=(%s,%s)", TAG, rel(tick), m0.mx, m0.my, tostring(b.mx), tostring(b.my)))
  end
  A.out = out
  if not alive and not A.dead then
    A.dead = tick
    g.log(string.format("%s_PILL_DEAD +%s p0=(%d,%d) shots=%d", TAG, rel(tick), m0.mx, m0.my, A.shots))
  end
  if tick - A.start >= RUN_END or A.died or (A.dead and tick - A.dead >= 200) then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("first=%s shots=%d trips=%d dead=%s p0_died=%s", rel(A.first), A.shots,
    A.trips, rel(A.dead), rel(A.died))
  if WANT == "bug" then return A.dead == nil and A.died == nil, s end
  return A.shots >= 3 and A.trips == 0 and A.dead ~= nil and A.died == nil, s
end
