-- refit_humandbl_off -- the bot makes a single take beside a safe double.
-- REFIT pair refit_humandbl_off / refit_humandbl_on (2026-12-28), knob
-- HUMAN_NEAR_KEEP_FREE_DBL.
--
-- Andrew's play game of Dec 28 2026 (Chew Toy 3, 2v2, viewer tick 11024):
-- p0 is the bot team-mate, p3 is the human.
--
-- THE BUG: p0 chose pill #5 (viewer #6) for its double take with pill #4
-- (viewer #5): safe, 2 kills, no walls to build. When the take was planned,
-- the human stood 4 tiles away, so the rule "no wall shield near a human"
-- (PPT_SKIP reason=human_ally_4_away) turned it into a plain single take.
--
-- THE MAP, maps/refit_humandbl_off.map (the pair's maps are the same file), is the
-- game's field at engine tick 10500 from the brainrec.btr (debug series
-- 20261228_194200, part 2).
--
-- THE STATE (engine 10500): every pill's square, owner and armour; every
-- base's owner and stock; every tank's square; p0's stocks. No pill anger is
-- set. p0 is a fresh HELM GoalHunter and picks its own goals.
--
-- THE HUMAN p3 runs tests/brains/human_steps.lua, which only presses keys.
-- cfg=HUMAN_TEST_SEATS=8 makes p0 read seat 3 as a human.
-- It stands on (138,118), shoots our pill #7 (viewer #8) dead, as Andrew
-- did, then drives his recorded loop past (141,120) and back.
-- It takes 1 percent damage, so a stray shell cannot end the run.
--
-- THE ENEMIES p1 and p2 stand on their recorded squares with the idle brain.
--
-- PASS (the script verdict):
--   off (WANT bug): pill #4 is still alive BOTH engine ticks after #5 died.
--   on  (WANT fix): pills #5 and #4 are both dead inside that time, and
--     p0 is alive.
--
-- Clock: game.tick() counts 100 a second. Brain t is half of it.
--
-- GATE: ticks=7000 bots=0 ai=yesfull gametype=open seed=42

local TOKENS = "cfg=TEST_FORCE_GOAL_RELEASE=true,cfg=HUMAN_TEST_SEATS=8,cfg=HUMAN_NEAR_KEEP_FREE_DBL=false"
local WANT   = "bug"          -- "bug" or "fix"
local TAG    = "HUMANDBL"

local PILL    = 5             -- (141,125), neutral, 13 armour, as recorded
local PILL2   = 4             -- (141,126), neutral, 12 armour, as recorded
local BOTH    = 600           -- engine ticks from one death to the other (6 s)
local RUN_END = 4000          -- engine ticks after the start (40 s)

-- o = owner seat, 255 = neutral. c = the seat carrying it.
local PILLS = {
  [0] = { x = 111, y = 126, o = 255, a = 13 },
  [1] = { x = 111, y = 127, o = 255, a = 14 },
  [2] = { x = 121, y = 123, o = 2, a = 15 },
  [3] = { x = 120, y = 133, o = 255, a = 15 },
  [4] = { x = 141, y = 126, o = 255, a = 12 },
  [5] = { x = 141, y = 125, o = 255, a = 13 },
  [6] = { x = 141, y = 124, o = 3, a = 15 },
  [7] = { x = 139, y = 120, o = 3, a = 3 },
  [8] = { x = 131, y = 116, o = 3, a = 15 },
  [9] = { x = 124, y = 111, o = 3, a = 15 },
  [10] = { x = 126, y = 141, o = 255, a = 14 },
  [11] = { x = 127, y = 141, o = 255, a = 12 },
  [12] = { x = 134, y = 135, o = 1, a = 15 },
  [13] = { x = 129, y = 140, o = 1, a = 15 },
  [14] = { x = 139, y = 121, o = 3, a = 0, c = 3 },
  [15] = { x = 119, y = 120, o = 255, a = 5 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 2, 90, 90, 90 },
  [1] = { 1, 90, 90, 90 },
  [2] = { 2, 90, 90, 90 },
  [3] = { 1, 90, 90, 90 },
  [4] = { 1, 90, 68, 65 },
  [5] = { 1, 90, 90, 90 },
  [6] = { 2, 65, 90, 64 },
  [7] = { 2, 78, 90, 90 },
  [8] = { 0, 29, 82, 90 },
  [9] = { 0, 90, 90, 90 },
  [10] = { 0, 90, 72, 85 },
  [11] = { 3, 69, 90, 85 },
  [12] = { 3, 88, 90, 90 },
  [13] = { 2, 79, 70, 90 },
  [14] = { 0, 90, 90, 90 },
  [15] = { 3, 90, 90, 90 },
}
local TANKS = {
  [0] = { x = 134, y = 115, dir = 66, team = 1 },
  [1] = { x = 133, y = 134, dir = 160, team = 2 },
  [2] = { x = 101, y = 131, dir = 100, team = 2 },
  [3] = { x = 138, y = 118, dir = 108, team = 1 },
}
local P0 = { armour = 40, shells = 17, mines = 0, trees = 16 }
local P3 = { armour = 40, shells = 20, mines = 0, trees = 0 }
local P0_BOAT = false
local STEPS = { s1 = "wait:300 kill:139.120 wait:60 go:138.119 go:141.120", s2 = "go:140.117 go:139.116 wait:120 go:138.117", s3 = "wait:60 go:134.119" }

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
  -- The double take of #5 and #4 is in p0's cache by now. Pin p0 to it, as
  -- it chose in the game; the pin lets go when the take aims.
  if rt >= 150 and not A.pinned then
    A.pinned = true
    g.bot_init(0, g.init_tokens("cfg=TEST_FORCE_GOAL=attack_pill:141:125"))
  end
  for _, n in ipairs({ PILL, PILL2 }) do
    local pl = g.pill(n + 1)
    if pl and pl.armour == 0 and not A["k" .. n] then
      A["k" .. n] = tick
      g.log(string.format("%s_PILL_DEAD +%d pill #%d p0=(%d,%d) armour=%d human=(%d,%d)", TAG, rt, n,
        m0.mx, m0.my, m0.armour or -1, m3.mx, m3.my))
    end
  end
  local k1, k2 = A["k" .. PILL], A["k" .. PILL2]
  local first = k1 and k2 and math.min(k1, k2) or k1 or k2
  local done = rt >= RUN_END or A.died or (k1 and k2 and tick - math.max(k1, k2) >= 700)
    or (first and tick - first > BOTH)
  if done then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local k1, k2 = A["k" .. PILL], A["k" .. PILL2]
  local s = string.format("dead #%d=%s #%d=%s p0 died=%s", PILL, rel(k1), PILL2, rel(k2), rel(A.died))
  local ok = k1 ~= nil and k2 ~= nil and math.abs(k1 - k2) <= BOTH and A.died == nil
  if WANT == "bug" then return (k1 or k2) ~= nil and not ok, s end
  return ok, s
end
