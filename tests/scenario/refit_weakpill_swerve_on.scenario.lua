-- refit_weakpill_swerve_on -- a pill with 3 health: the bot turns away once its shells in the air finish it.
-- Made from refit_weakpill_on: target health 3, reload 25; pill #12 (viewer) is ours
-- here, so that only the target shoots.
-- Not a replay: it checks the swerve way of the rule (2026-12-30), knob
-- WEAK_PILL_STRAIGHT.
--
-- John's report: bots do not go in a straight line to kill a mostly damaged
-- pill, they drive a big arc around it.
--
-- THE GAME: hvm29 r01_g06 (Chew Toy 3 Corners), recorded p1, brain t=104011
-- (engine 208020, debug series 20261228_140809 part 20). The bot is on
-- (122,130), 6 squares from enemy pill #9 (viewer #10) on (123,136), which has
-- 2 health. It has 40 armour and 19 shells.
--
-- THE BUG: the take picks a covered spot at (128.0,130.9). The bot drives
-- north and round to it, and fires its first shot 9.7 s later.
--
-- THE MAP, maps/refit_weakpill_swerve_on.map, is the
-- game's field at engine tick 208020 from the brainrec.btr.
--
-- THE STATE: every pill's square, owner and armour; every base's owner and
-- stock; every tank's square; the bot's stocks. Seats 0 and 1 are swapped, so
-- the bot under test is p0. It is a fresh HELM GoalHunter, learned goals on.
-- The take is given by cfg=TEST_FORCE_GOAL, which lets go at the aim.
-- The bot carries pill #2, as in the game.
-- cfg=TEST_FORCE_PT2_DEG pins the covered plan to the angle the game chose (39):
-- without it the fresh bot takes a spot 1.5 squares behind it, waits 5 s there
-- and loses 25 armour.
-- NOT copied: its builder (out in the game, in the tank here).
--
-- ANGER: the game's pill had been shot (anger 0.74), and that is what makes
-- the bot plan a covered take. So there is a WARM-UP of 4 s before the start:
-- p0 is held on its square, the pill is ours for that time (it does not shoot,
-- and the order waits), and it drops from 5 to 2 health in p0's sight. At the
-- start it goes back to its enemy owner at a hot pill's fire speed.
--
-- The other tanks stand on their recorded squares with the idle brain.
--
-- PASS (the script verdict).
--   off (WANT bug): the first shot is later than 5 s, or never.
--   on  (WANT fix): the pill is dead within 5 s and p0 is alive.
--
-- Clock: game.tick() counts 100 a second. Brain t is half of it.
--
-- GATE: ticks=7000 bots=0 ai=yesfull gametype=open seed=42

local TOKENS = "cfg=TEST_FORCE_GOAL=attack_pill:123:136,cfg=TEST_FORCE_GOAL_RELEASE=true,cfg=TEST_FORCE_PT2_DEG=123:136:39,cfg=WEAK_PILL_STRAIGHT=true"
local WANT   = "fix"          -- "bug" or "fix"
local TAG    = "WEAKPILL"

local CARRIED = 2             -- the pill in the bot's tank, as recorded
local PILL    = 9             -- (123,136), an enemy's, 2 armour, as recorded
local RUN_END = 2000          -- engine ticks after the start (20 s)
local LATE    = 500           -- engine ticks (5 s)

local PILLS = {   -- o = owner seat
  [0] = { x = 123, y = 131, o = 0, a = 14 },
  [1] = { x = 109, y = 134, o = 2, a = 12 },
  [2] = { x = 141, y = 129, o = 0, a = 0 },
  [3] = { x = 110, y = 134, o = 3, a = 15 },
  [4] = { x = 132, y = 133, o = 0, a = 15 },
  [5] = { x = 115, y = 129, o = 1, a = 15 },
  [6] = { x = 122, y = 119, o = 1, a = 15 },
  [7] = { x = 127, y = 132, o = 0, a = 15 },
  [8] = { x = 123, y = 123, o = 0, a = 14 },
  [9] = { x = 123, y = 136, o = 3, a = 2 },
  [10] = { x = 134, y = 128, o = 1, a = 15 },
  [11] = { x = 122, y = 140, o = 2, a = 15 },
  [12] = { x = 133, y = 135, o = 0, a = 14 },
  [13] = { x = 145, y = 118, o = 0, a = 15 },
  [14] = { x = 130, y = 126, o = 1, a = 15 },
  [15] = { x = 109, y = 132, o = 1, a = 15 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 1, 4, 4, 4 },
  [1] = { 3, 47, 8, 68 },
  [2] = { 0, 62, 28, 90 },
  [3] = { 3, 12, 12, 12 },
  [4] = { 2, 50, 12, 60 },
  [5] = { 3, 53, 8, 60 },
  [6] = { 1, 4, 2, 4 },
  [7] = { 0, 24, 16, 22 },
  [8] = { 1, 64, 52, 64 },
  [9] = { 0, 8, 8, 8 },
  [10] = { 1, 49, 4, 84 },
  [11] = { 0, 90, 24, 90 },
  [12] = { 1, 60, 68, 80 },
  [13] = { 0, 90, 73, 90 },
  [14] = { 0, 24, 24, 24 },
  [15] = { 0, 42, 52, 90 },
}
local TANKS = {
  [0] = { x = 122, y = 130, dir = 122, team = 1 },
  [1] = { x = 138, y = 142, dir = 193, team = 1 },
  [2] = { x = 108, y = 139, dir = 8,   team = 2 },
  [3] = { x = 120, y = 142, dir = 58,  team = 2 },
}
local STOCKS = { [0] = { armour = 40, shells = 19, mines = 24, trees = 16 } }
local WARM   = 400                                   -- engine ticks of warm-up
local HITS   = { [350] = 4, [380] = 3 }   -- warm-up tick -> armour

local frame, phase, A = 0, "setup", { shots = 0, far = 0 }

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

function on_choose_start(g, p) return (p % 4) + 1 end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" and (n ~= 0 or phase ~= "run") then return false end
  return nil
end

function can_build(g, p, action, x, y, n)
  if p ~= 0 or phase ~= "run" then return false end
  return nil
end

function on_tank_killed(g, p, killer, cause, scripted)
  if phase ~= "run" or p ~= 0 or A.died then return end
  A.died = g.tick()
  g.log(string.format("%s_TANK_DIED +%s cause=%s", TAG, rel(g.tick()), tostring(cause)))
end

local function set_world(g)
  for i = 0, 15 do
    local s, n = PILLS[i], i + 1
    g.move_pill(n, s.x, s.y); g.set_pill_owner(n, s.o); g.set_pill_armour(n, s.a)
    local b = BASES[i]
    g.set_base_owner(n, b[1], true); g.set_base_stock(n, b[2], b[3], b[4])
  end
  g.set_pill_owner(PILL + 1, 0); g.set_pill_armour(PILL + 1, 5)
  g.set_pill_owner(12, 0)
  g.give_pill(0, CARRIED + 1)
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
    for p = 1, 3 do
      if frame == 2 * p then
        g.spawn_bot{ slot = p, name = (p == 1 and "ally p" or "enemy p") .. p, brain = "idle", team = TANKS[p].team, start = p + 1 }
      end
    end
    if not (g.tank(1) and g.tank(2) and g.tank(3)) then return end
    if frame >= 20 then for p = 1, 3 do hold(g, p) end end
    if frame == 44 then
      local u, err = g.spawn_bot{ slot = 0, name = "HELM p0", team = 1, start = 1, init = g.init_tokens(TOKENS) }
      if u == nil then g.log(TAG .. " spawn_bot(p0) failed: " .. tostring(err)) end
      phase = "wait_p0"
    end
    return
  end
  for p = 1, 3 do hold(g, p) end
  local m0 = g.tank(0)
  if phase == "wait_p0" then
    if not m0 then return end
    for p = 0, 3 do put(g, p) end
    set_world(g)
    for p = 1, 3 do g.set_modifiers(p, { taken = 1 }) end
    A.warm = tick
    phase = "warm"
    return
  end
  if phase == "warm" then
    if not m0 then return end
    hold(g, 0)
    local a = HITS[tick - A.warm]
    if a then g.set_pill_armour(PILL + 1, a) end
    if tick - A.warm < WARM then return end
    put(g, 0)
    g.set_stocks(0, STOCKS[0])
    g.set_pill_owner(PILL + 1, PILLS[PILL].o); g.set_pill_armour(PILL + 1, 3)
    g.set_pill_speed(PILL + 1, 25)
    A.start, A.sh = tick, STOCKS[0].shells
    g.log(string.format("%s_START t=%d want=%s", TAG, tick, WANT))
    phase = "run"
    return
  end
  if phase ~= "run" or not m0 then return end
  local pl = g.pill(PILL + 1)
  local alive = pl and not pl.in_tank and pl.armour > 0
  if alive then
    local dx, dy = m0.mx - TANKS[0].x, m0.my - TANKS[0].y
    A.far = math.max(A.far, math.sqrt(dx * dx + dy * dy))
  end
  if m0.shells < A.sh and alive then
    A.shots = A.shots + A.sh - m0.shells
    if not A.first then
      A.first = tick
      g.log(string.format("%s_FIRST_SHOT +%s p0=(%d,%d) pill=%d", TAG, rel(tick), m0.mx, m0.my, pl.armour))
    end
  end
  A.sh = m0.shells
  if not alive and not A.dead then
    A.dead, A.arm = tick, m0.armour
    g.log(string.format("%s_PILL_DEAD +%s p0=(%d,%d) shots=%d armour=%d", TAG, rel(tick), m0.mx, m0.my, A.shots, m0.armour))
  end
  if tick - A.start >= RUN_END or A.died or (A.dead and tick - A.dead >= 600) then
    phase = "done"
    local s = string.format("first=%s shots=%d dead=%s armour=%s farthest=%.1f p0_died=%s",
      rel(A.first), A.shots, rel(A.dead), tostring(A.arm), A.far, rel(A.died))
    if WANT == "bug" then verdict(A.first == nil or A.first - A.start > LATE, s)
    else verdict(A.dead ~= nil and A.dead - A.start <= LATE and A.died == nil, s) end
  end
end
