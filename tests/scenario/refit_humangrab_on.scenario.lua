-- refit_humangrab_on -- the kill claim ends when a human goes for the body.
-- REFIT pair refit_humangrab_off / refit_humangrab_on (2026-12-28), knob
-- HUMAN_YIELD_KILL_GRAB.
--
-- Andrew's play game of Dec 28 2026 (Chew Toy 3, 2v2, viewer tick 3386):
-- p0 is the bot team-mate, p3 is the human.
--
-- THE BUG: HUMAN_PILL_YIELD worked. When pill #9 (viewer #10) died, the brain
-- gave the human the claim and dropped its own goal (HUMAN_CLAIM_DROP). But
-- goal selection has a rule above the pool, "I killed it, I grab it"
-- (state.kill_pickup), and it picked the same pill again on the same tick:
-- 154 drops and picks in 155 brain ticks, side by side with the human.
--
-- THE MAP, maps/refit_humangrab_on.map (the pair's maps are the same file), is the
-- game's field at engine tick 2800 from the brainrec.btr (debug series
-- 20261228_194200, part 1).
--
-- THE STATE (engine 2800): every pill's square, owner and armour; every
-- base's owner and stock; every tank's square; p0's stocks. No pill anger is
-- set. p0 is a fresh HELM GoalHunter and picks its own goals.
--
-- THE HUMAN p3 runs tests/brains/human_steps.lua, which only presses keys.
-- cfg=HUMAN_TEST_SEATS=8 makes p0 read seat 3 as a human.
-- It waits on (115,111), then, just before pill #9 dies, drives the way Andrew
-- drove: south to (115,114), east along row 114, and onto the pill.
-- It takes 1 percent damage, so a stray shell cannot end the run.
--
-- THE ENEMIES p1 and p2 stand on their recorded squares with the idle brain.
--
-- START CHANGES (2026-12-30), so the pair still shows its bug with learned
-- goals on: base #2 starts as the human's (neutral in the game), or p0 now
-- goes to capture it first; and the human waits 8.4 s, not 8.3 s.
--
-- PASS (the script verdict):
--   off (WANT bug): p0 takes pill #9 from in front of the human.
--   on  (WANT fix): the human picks up pill #9.
-- How near p0 comes to it is logged only. With the fix on, p0 drops the pill
-- and may still drive past it on the way to a base.
-- The human's wait matters: at 400 he takes the pill on both sides, and from
-- 440 he starts too late for p0 to see that he goes for it. 420 shows the
-- difference with and without the gunsight change of PR #825, which changes
-- the first tick of a turn a little.
--
-- Clock: game.tick() counts 100 a second. Brain t is half of it.
--
-- GATE: ticks=7000 bots=0 ai=yesfull gametype=open seed=42

local TOKENS = "cfg=HUMAN_TEST_SEATS=8,cfg=HUMAN_YIELD_KILL_GRAB=true,cfg=TEST_FORCE_GOAL=attack_pill:122:113,cfg=TEST_FORCE_GOAL_RELEASE=true"
local WANT   = "fix"          -- "bug" or "fix"
local TAG    = "HUMANGRAB"

local PILL    = 9             -- (122,113), neutral, 4 armour, as recorded
local RUN_END = 1500          -- engine ticks after the start (15 s)

-- o = owner seat, 255 = neutral. c = the seat carrying it.
local PILLS = {
  [0] = { x = 111, y = 126, o = 255, a = 15 },
  [1] = { x = 111, y = 127, o = 255, a = 15 },
  [2] = { x = 113, y = 130, o = 255, a = 15 },
  [3] = { x = 120, y = 133, o = 255, a = 15 },
  [4] = { x = 141, y = 126, o = 255, a = 12 },
  [5] = { x = 141, y = 125, o = 255, a = 13 },
  [6] = { x = 139, y = 122, o = 255, a = 15 },
  [7] = { x = 126, y = 111, o = 255, a = 14 },
  [8] = { x = 125, y = 111, o = 255, a = 15 },
  [9] = { x = 122, y = 113, o = 255, a = 4 },
  [10] = { x = 126, y = 141, o = 255, a = 14 },
  [11] = { x = 127, y = 141, o = 255, a = 13 },
  [12] = { x = 130, y = 139, o = 255, a = 15 },
  [13] = { x = 133, y = 132, o = 255, a = 15 },
  [14] = { x = 132, y = 119, o = 255, a = 15 },
  [15] = { x = 119, y = 120, o = 255, a = 15 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 2, 90, 90, 90 },
  [1] = { 1, 90, 90, 90 },
  [2] = { 3, 90, 90, 90 },
  [3] = { 1, 90, 90, 90 },
  [4] = { 1, 90, 90, 90 },
  [5] = { 1, 90, 90, 90 },
  [6] = { 2, 90, 90, 90 },
  [7] = { 2, 90, 90, 90 },
  [8] = { 0, 90, 90, 90 },
  [9] = { 0, 90, 90, 90 },
  [10] = { 0, 90, 90, 90 },
  [11] = { 3, 68, 85, 69 },
  [12] = { 3, 90, 90, 90 },
  [13] = { 2, 90, 90, 90 },
  [14] = { 0, 90, 90, 90 },
  [15] = { 3, 90, 90, 90 },
}
local TANKS = {
  [0] = { x = 116, y = 106, dir = 165, team = 1 },
  [1] = { x = 139, y = 143, dir = 32, team = 2 },
  [2] = { x = 110, y = 138, dir = 24, team = 2 },
  [3] = { x = 115, y = 111, dir = 128, team = 1 },
}
local P0 = { armour = 20, shells = 31, mines = 0, trees = 20 }
local P3 = { armour = 40, shells = 10, mines = 0, trees = 0 }
local P0_BOAT = false
local STEPS = { s1 = "wait:420 go:115.114 go:121.114", s2 = "go:122.113" }

-- The map loader puts road under a map pill on deep sea. Put the sea back.
local SEA_PILLS = {  }

function on_setup(g)
  for _, p in ipairs(SEA_PILLS) do g.set_tile(p[1], p[2], 0xFF) end
  if P0_BOAT then g.set_tile(TANKS[0].x, TANKS[0].y, 1) end
end

local frame, phase, spawned = 0, "setup", {}
local A = {}

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

function on_choose_start(g, p) return (p % 4) + 1 end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" and (n ~= 0 or phase ~= "run") then return false end
  return nil
end

function can_build(g, p, action, x, y, n)
  if p ~= 0 then return false end
  return nil
end

function on_tank_killed(g, p, killer, cause, scripted)
  if phase ~= "run" or p ~= 0 or A.died then return end
  A.died = g.tick()
  g.log(string.format("%s_TANK_DIED +%s cause=%s", TAG, rel(g.tick()), tostring(cause)))
end

function on_pill_picked_up(g, n, p, scripted)
  if scripted or phase ~= "run" then return end
  g.log(string.format("%s_PICKUP +%s pill #%d by p%d", TAG, rel(g.tick()), n - 1, p))
  if n - 1 == PILL and not A.pick then A.pick, A.pick_p = g.tick(), p end
end

local function set_world(g)
  for i = 0, 15 do
    local s, n = PILLS[i], i + 1
    local cur = g.pill(n)
    if not (cur and cur.in_tank) then
      g.move_pill(n, s.x, s.y)
      if s.o == 255 then g.set_pill_owner(n) else g.set_pill_owner(n, s.o) end
      g.set_pill_armour(n, s.a)
      if s.c ~= nil then g.give_pill(s.c, n) end
    end
    local b = BASES[i]
    if b[1] == 255 then g.set_base_owner(n) else g.set_base_owner(n, b[1], true) end
    g.set_base_stock(n, b[2], b[3], b[4])
  end
end

local function hold(g, p)
  local t, s = g.tank(p), TANKS[p]
  if t and not t.dead and (t.mx ~= s.x or t.my ~= s.y) then
    g.teleport(p, s.x, s.y, s.dir); g.set_speed(p, 0)
  end
end

function on_tick(g, tick)
  frame = frame + 1
  for _, p in ipairs({ 1, 2 }) do
    if not spawned[p] and frame >= 2 * p then
      spawned[p] = true
      g.spawn_bot{ slot = p, name = "enemy p" .. p, brain = "idle", team = 2, start = (p % 4) + 1 }
    end
  end
  if phase == "setup" then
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
  if m3 and phase == "wait_p0" then hold(g, 3) end
  if not (m0 and m3) then return end
  if phase == "wait_p0" then
    set_world(g)
    for _, p in ipairs({ 0, 3 }) do
      local s = TANKS[p]
      g.teleport(p, s.x, s.y, s.dir); g.set_speed(p, 0)
    end
    g.set_stocks(0, P0)
    g.set_stocks(3, P3)
    g.set_modifiers(3, { taken = 1 })
    phase = P0_BOAT and "prep" or "go"
    if P0_BOAT then
      -- The game's plan was made while hostile pill #10 was freshly shot
      -- (4 shells). The human shoots it here; pill #6 lives until it is done,
      -- so p0 makes its boat plan after the shots, as in the game.
      g.set_pill_armour(PILL + 1, 5)
      g.set_pill_armour(HOT_PILL + 1, 15)
      STEPS.go = "1"
      g.bot_init(3, STEPS)
    end
  end
  if phase == "prep" then
    hold(g, 0)
    if g.pill(HOT_PILL + 1).armour > 11 then return end
    g.set_pill_armour(PILL + 1, 0)
    g.set_stocks(0, P0)
    phase = "board"
  end
  if phase == "board" then
    -- set_boat refuses deep sea, so p0's square is river (on_setup) until he
    -- is aboard, then deep sea again.
    if not g.set_boat(0, true) then return end
    g.set_speed(0, 16)
    g.set_tile(TANKS[0].x, TANKS[0].y, 0xFF)
    phase = "go"
  end
  if phase == "go" then
    if not P0_BOAT then
      STEPS.go = "1"
      g.bot_init(3, STEPS)
    end
    A.start = tick
    g.log(string.format("%s_START t=%d want=%s", TAG, tick, WANT))
    phase = "run"
    return
  end
  if phase ~= "run" then return end
  local rt = tick - A.start
  local pl = g.pill(PILL + 1)
  if pl and not pl.in_tank and pl.armour == 0 and not A.dead_t then
    A.dead_t = tick
    g.log(string.format("%s_PILL_DEAD +%d p0=(%d,%d) human=(%d,%d)", TAG, rt, m0.mx, m0.my, m3.mx, m3.my))
  end
  if A.dead_t and not A.pick then
    local d = math.max(math.abs(m0.mx - 122), math.abs(m0.my - 113))
    if d < (A.dmin or 99) then A.dmin = d end
  end
  local done = rt >= RUN_END or (A.pick and tick - A.pick >= 200)
  if done then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("dead=%s pick=%s by=%s closest p0=%s", rel(A.dead_t), rel(A.pick),
    tostring(A.pick_p), tostring(A.dmin))
  if WANT == "bug" then return A.dead_t ~= nil and A.pick_p == 0, s end
  return A.dead_t ~= nil and A.pick_p == 3, s
end
