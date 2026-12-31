-- refit_boatland_off -- the boat has the pill and circles in deep sea.
-- REFIT pair refit_boatland_off / refit_boatland_on (2026-12-28), knob
-- SEA_NOGO_LAND_EXIT and SEA_NOGO_REFRESH.
--
-- Andrew's play game of Dec 28 2026 (Chew Toy 3, 2v2, viewer tick 26174):
-- p0 is the bot team-mate, p3 is the human.
--
-- THE BUG: p0 took dead pill #6 (viewer #7) out of the deep sea by boat, then
-- circled in 3x3 squares for 105 s with the pill aboard and drowned. The
-- no-go brake (water a hostile pill has in range) took the FASTER key away
-- at every speed within 1.5 tiles of a marked square, so the boat stayed at
-- speed 8. A boat leaves the water only at full speed (64).
--
-- THE MAP, maps/refit_boatland_off.map (the pair's maps are the same file), is the
-- game's field at engine tick 25700 from the brainrec.btr (debug series
-- 20261228_194200, part 3).
--
-- THE STATE (engine 25700): every pill's square, owner and armour; every
-- base's owner and stock; every tank's square; p0's stocks. No pill anger is
-- set. p0 is a fresh HELM GoalHunter and picks its own goals.
--
-- THE HUMAN p3 runs tests/brains/human_steps.lua, which only presses keys.
-- cfg=HUMAN_TEST_SEATS=8 makes p0 read seat 3 as a human.
-- It shoots hostile pill #10 (viewer #11) 4 times, as it was shot in the
-- game before the boat plan, then drives to its recorded square (139,147).
-- It takes 1 percent damage, so a stray shell cannot end the run.
--
-- THE ENEMIES p1 and p2 stand on their recorded squares with the idle brain.
--
-- START CHANGE (2026-12-30): REPOSITION_DISABLE_WITH_HUMAN_ALLIES=true, the
-- rule of the game's day. With repositioning beside a human (its default is
-- on since Dec 28), p0 moves a pill and never goes to sea for pill #6.
--
-- PASS (the script verdict), after p0 has pill #6:
--   off (WANT bug): p0 is still afloat AFLOAT engine ticks later, or drowned.
--   on  (WANT fix): p0 is on land within AFLOAT engine ticks, alive.
--
-- Clock: game.tick() counts 100 a second. Brain t is half of it.
--
-- GATE: ticks=7000 bots=0 ai=yesfull gametype=open seed=42

local TOKENS = "cfg=HUMAN_TEST_SEATS=8,cfg=SEA_NOGO_LAND_EXIT=false,cfg=SEA_NOGO_REFRESH=false,cfg=REPOSITION_DISABLE_WITH_HUMAN_ALLIES=true"
local WANT   = "bug"          -- "bug" or "fix"
local TAG    = "BOATLAND"

local PILL    = 6             -- (141,142), ours, dead in deep sea
local HOT_PILL = 10           -- (134,139), hostile, shot 4 times before the plan
local AFLOAT  = 800           -- engine ticks from the pickup to be ashore (8 s)
local RUN_END = 5500          -- engine ticks after the start (55 s)

-- o = owner seat, 255 = neutral. c = the seat carrying it.
local PILLS = {
  [0] = { x = 112, y = 127, o = 2, a = 15 },
  [1] = { x = 111, y = 127, o = 2, a = 0, c = 2 },
  [2] = { x = 121, y = 123, o = 2, a = 15 },
  [3] = { x = 114, y = 117, o = 1, a = 15 },
  [4] = { x = 137, y = 134, o = 3, a = 15 },
  [5] = { x = 139, y = 140, o = 3, a = 14 },
  [6] = { x = 141, y = 142, o = 3, a = 0 },
  [7] = { x = 136, y = 126, o = 3, a = 15 },
  [8] = { x = 131, y = 116, o = 3, a = 15 },
  [9] = { x = 124, y = 111, o = 3, a = 15 },
  [10] = { x = 134, y = 139, o = 1, a = 11 },
  [11] = { x = 136, y = 143, o = 3, a = 0, c = 3 },
  [12] = { x = 136, y = 137, o = 3, a = 13 },
  [13] = { x = 129, y = 140, o = 1, a = 15 },
  [14] = { x = 134, y = 133, o = 3, a = 13 },
  [15] = { x = 114, y = 116, o = 0, a = 0 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 0, 23, 23, 23 },
  [1] = { 1, 63, 51, 90 },
  [2] = { 2, 90, 90, 90 },
  [3] = { 1, 90, 90, 90 },
  [4] = { 1, 78, 79, 90 },
  [5] = { 1, 65, 81, 90 },
  [6] = { 2, 90, 90, 90 },
  [7] = { 2, 23, 90, 90 },
  [8] = { 0, 59, 90, 90 },
  [9] = { 0, 90, 55, 90 },
  [10] = { 0, 90, 90, 90 },
  [11] = { 3, 90, 90, 90 },
  [12] = { 3, 90, 90, 90 },
  [13] = { 2, 90, 90, 90 },
  [14] = { 0, 83, 36, 90 },
  [15] = { 3, 90, 90, 90 },
}
local TANKS = {
  [0] = { x = 149, y = 141, dir = 154, team = 1 },
  [1] = { x = 115, y = 121, dir = 253, team = 2 },
  [2] = { x = 113, y = 121, dir = 37, team = 2 },
  [3] = { x = 136, y = 142, dir = 240, team = 1 },
}
local P0 = { armour = 40, shells = 12, mines = 0, trees = 1 }
local P3 = { armour = 40, shells = 20, mines = 0, trees = 0 }
local P0_BOAT = true
local STEPS = { s1 = "fire:134.139:4", s2 = "go:137.144", s3 = "go:139.147" }

-- The map loader puts road under a map pill on deep sea. Put the sea back.
local SEA_PILLS = { { 141, 142 } }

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
  if A.pick and not A.land and not m0.dead and not m0.boat then
    A.land = tick
    g.log(string.format("%s_ASHORE +%d (%d,%d)", TAG, rt, m0.mx, m0.my))
  end
  local done = rt >= RUN_END or A.died or (A.pick and tick - A.pick >= 1500)
  if done then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("pick=%s by=%s ashore=%s died=%s", rel(A.pick), tostring(A.pick_p), rel(A.land),
    rel(A.died))
  local ok = A.pick_p == 0 and A.died == nil and A.land ~= nil and A.land - A.pick <= AFLOAT
  if WANT == "bug" then return A.pick_p == 0 and not ok, s end
  return ok and A.died == nil, s
end
