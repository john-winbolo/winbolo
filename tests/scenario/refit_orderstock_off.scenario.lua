-- refit_orderstock_off -- the ordered bot refuels though it has the shells.
-- REFIT pair refit_orderstock_off / refit_orderstock_on (2026-12-28), knob
-- ORDER_OBEY_NOW.
--
-- Andrew, Dec 28 2026: "One frustration people have is giving the bot a
-- command and it seems to ignore you."
--
-- THE CASE: a 2v2 game on Dec 28 2026 with a person on the bot's side, engine tick 33708. p0 is the bot,
-- p3 is the person who orders it.
-- THE BUG: p0 had 25 armour and 15 shells, enough for pill #2 (viewer #3)
-- with 15 armour. It stayed on its base for 5.2 s because 15 shells is under
-- SHELLS_LOW (19).
--
-- THE MAP, maps/refit_orderstock_off.map (the pair's maps are the same file), is the
-- game's field at engine tick 33690 from the brainrec.btr (debug series
-- 20261228_223252, part 4).
--
-- THE STATE (engine 33690): every pill's square, owner and armour; every
-- base's owner and stock; every tank's square; p0's stocks. No pill anger is
-- set. p0 is a fresh HELM GoalHunter and picks its own goals.
--
-- p3 stands still (idle brain) and types the order "!attack pill 2"
-- 1 s after the start.
-- cfg=HUMAN_TEST_SEATS=8 makes p0 read seat 3 as a person. The enemies p1
-- and p2 stand on their recorded squares with the idle brain. Nobody but p0
-- can die.
--
-- PASS (the script verdict):
--   off (WANT bug): p0 is still at the base QUICK engine ticks after the order.
--   on  (WANT fix): it has left.
--
-- Clock: game.tick() counts 100 a second. Brain t is half of it.
--
-- GATE: ticks=7000 bots=0 ai=yesfull gametype=open seed=42

local TOKENS = "cfg=HUMAN_TEST_SEATS=8,cfg=ORDER_OBEY_NOW=false"
local WANT   = "bug"          -- "bug" or "fix"
local TAG    = "ORDERSTOCK"

local SAY     = "!attack pill 2"     -- brain pill #2 (Log Viewer #3)
local PILL    = 2
local BX, BY  = 133, 133      -- the base p0 is at
local QUICK   = 300           -- engine ticks from the order to be 5 squares off the base (3 s)
local RUN_END = 4500          -- engine ticks after the start (45 s)

-- o = owner seat, 255 = neutral. c = the seat carrying it.
local PILLS = {
  [0] = { x = 110, y = 118, o = 2, a = 14 },
  [1] = { x = 112, y = 119, o = 2, a = 14 },
  [2] = { x = 115, y = 116, o = 2, a = 15 },
  [3] = { x = 110, y = 130, o = 2, a = 0, c = 2 },
  [4] = { x = 113, y = 113, o = 3, a = 15 },
  [5] = { x = 141, y = 125, o = 3, a = 0, c = 3 },
  [6] = { x = 140, y = 114, o = 3, a = 15 },
  [7] = { x = 133, y = 118, o = 3, a = 15 },
  [8] = { x = 141, y = 124, o = 3, a = 0, c = 3 },
  [9] = { x = 118, y = 119, o = 3, a = 15 },
  [10] = { x = 118, y = 113, o = 3, a = 13 },
  [11] = { x = 136, y = 125, o = 3, a = 15 },
  [12] = { x = 123, y = 137, o = 1, a = 15 },
  [13] = { x = 133, y = 132, o = 0, a = 14 },
  [14] = { x = 109, y = 130, o = 1, a = 15 },
  [15] = { x = 112, y = 113, o = 2, a = 15 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 0, 6, 6, 6 },
  [1] = { 2, 90, 90, 90 },
  [2] = { 1, 88, 74, 90 },
  [3] = { 2, 90, 90, 90 },
  [4] = { 2, 90, 88, 90 },
  [5] = { 2, 90, 90, 90 },
  [6] = { 1, 54, 83, 90 },
  [7] = { 1, 90, 46, 90 },
  [8] = { 0, 27, 48, 90 },
  [9] = { 0, 90, 90, 90 },
  [10] = { 0, 90, 39, 90 },
  [11] = { 3, 90, 89, 90 },
  [12] = { 3, 90, 90, 90 },
  [13] = { 1, 90, 90, 90 },
  [14] = { 0, 80, 90, 90 },
  [15] = { 3, 90, 90, 90 },
}
local TANKS = {
  [0] = { x = 134, y = 133, dir = 83, team = 1 },
  [1] = { x = 133, y = 135, dir = 159, team = 2 },
  [2] = { x = 120, y = 131, dir = 101, team = 2 },
  [3] = { x = 123, y = 109, dir = 125, team = 1 },
}
local P0 = { armour = 25, shells = 15, mines = 0, trees = 8 }

-- The map loader puts road under a map pill on deep sea. Put the sea back.
local SEA_PILLS = {  }

function on_setup(g)
  for _, p in ipairs(SEA_PILLS) do g.set_tile(p[1], p[2], 0xFF) end
end

local frame, phase = 0, "setup"
local A = { pings = {} }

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
  for p = 1, 3 do
    if frame == 2 * p then
      g.spawn_bot{ slot = p, name = (p == 3) and "Person p3" or ("enemy p" .. p), brain = "idle",
                   team = TANKS[p].team, start = (p % 4) + 1 }
    end
  end
  if phase == "setup" then
    if not (g.tank(1) and g.tank(2) and g.tank(3)) then return end
    if frame >= 20 then for p = 1, 3 do hold(g, p) end end
    if frame == 30 then set_world(g) end
    if frame == 44 then
      local u, err = g.spawn_bot{ slot = 0, name = "HELM p0", team = 1, start = 1, init = g.init_tokens(TOKENS) }
      if u == nil then g.log(TAG .. " spawn_bot(p0) failed: " .. tostring(err)) end
      phase = "wait_p0"
    end
    return
  end
  for p = 1, 3 do hold(g, p) end
  local m0 = g.tank(0)
  if not m0 then return end
  if phase == "wait_p0" then
    set_world(g)
    local s = TANKS[0]
    g.teleport(0, s.x, s.y, s.dir); g.set_speed(0, 0)
    g.set_stocks(0, P0)
    A.start = tick
    g.log(string.format("%s_START t=%d want=%s", TAG, tick, WANT))
    phase = "run"
    return
  end
  if phase ~= "run" then return end
  local rt = tick - A.start
  if not A.sent and rt >= 100 then
    A.sent = tick
    g.log(string.format("%s_ORDER +%d p0=(%d,%d) armour=%d shells=%d", TAG, rt, m0.mx, m0.my, m0.armour or -1, m0.shells or -1))
    g.say(3, SAY)
  end
  if A.sent and not A.left and math.max(math.abs(m0.mx - BX), math.abs(m0.my - BY)) > 4 then
    A.left, A.left_sh = tick, m0.shells
    g.log(string.format("%s_LEFT_BASE +%d (%d after the order) armour=%d shells=%d", TAG, rt, tick - A.sent, m0.armour or -1, m0.shells or -1))
  end
  local pl = g.pill(PILL + 1)
  if A.sent and pl and pl.armour < PILLS[PILL].a and not A.hit then
    A.hit = tick
    g.log(string.format("%s_PILL_HIT +%d (%d after the order)", TAG, rt, tick - A.sent))
  end
  local done = A.died or rt >= RUN_END
  if done then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local d = A.left and A.left - A.sent
  local s = string.format("left base after=%s shells=%s pill hit=%s died=%s", tostring(d), tostring(A.left_sh), rel(A.hit), rel(A.died))
  local quick = d ~= nil and d <= QUICK
  if WANT == "bug" then return not quick, s end
  return quick, s
end
