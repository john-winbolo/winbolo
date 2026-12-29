-- refit_orderlock_on -- the ordered bot leaves the enemy base for the pill.
-- REFIT pair refit_orderlock_off / refit_orderlock_on (2026-12-28), knob
-- ORDER_OBEY_NOW.
--
-- Andrew, Dec 28 2026: "One frustration people have is giving the bot a
-- command and it seems to ignore you."
--
-- THE CASE: a 2v2 game on Dec 24 2026 with a person on the bot's side, engine tick 24296. p0 is the bot,
-- p3 is the person who orders it.
-- THE BUG: p0 had fired its first shell at enemy base #9 (viewer #10). The
-- order "attack pill #4" (viewer #5) won goal selection at once, but the
-- base commit lock (ATTACK_BASE_COMMIT_TICKS) kept attack_base for 269
-- brain ticks (5.4 s) more. A fresh brain does not choose that base by
-- itself, so here p3 orders base #9 first, then the pill.
--
-- THE MAP, maps/refit_orderlock_on.map (the pair's maps are the same file), is the
-- game's field at engine tick 24280 from the brainrec.btr (debug series
-- 20261224_205057, part 3).
--
-- THE STATE (engine 24280): every pill's square, owner and armour; every
-- base's owner and stock; every tank's square; p0's stocks. No pill anger is
-- set. p0 is a fresh HELM GoalHunter and picks its own goals.
--
-- p3 stands still (idle brain) and types the order "!attack pill 4"
-- on the tick p0's first shell lands on base #9.
-- cfg=HUMAN_TEST_SEATS=8 makes p0 read seat 3 as a person. The enemies p1
-- and p2 stand on their recorded squares with the idle brain. Nobody but p0
-- can die.
--
-- PASS (the script verdict):
--   off (WANT bug): the pill is not hit within QUICK engine ticks.
--   on  (WANT fix): it is.
--
-- Clock: game.tick() counts 100 a second. Brain t is half of it.
--
-- GATE: ticks=7000 bots=0 ai=yesfull gametype=open seed=42

local TOKENS = "cfg=HUMAN_TEST_SEATS=8,cfg=ORDER_OBEY_NOW=true"
local WANT   = "fix"          -- "bug" or "fix"
local TAG    = "ORDERLOCK"

local SAY     = "!attack pill 4"     -- brain pill #4 (Log Viewer #5)
local PILL    = 4
local SAY_FIRST = "!attack base 9"   -- a fresh brain does not pick this base alone
local BASE    = 9             -- (115,143), hostile, 63 armour, as recorded
local QUICK   = 600           -- engine ticks from the order to the first hit on the pill
local RUN_END = 3000          -- engine ticks after the start (30 s)

-- o = owner seat, 255 = neutral. c = the seat carrying it.
local PILLS = {
  [0] = { x = 121, y = 126, o = 0, a = 15 },
  [1] = { x = 113, y = 126, o = 3, a = 15 },
  [2] = { x = 139, y = 126, o = 1, a = 0, c = 1 },
  [3] = { x = 139, y = 124, o = 1, a = 0, c = 1 },
  [4] = { x = 113, y = 135, o = 1, a = 15 },
  [5] = { x = 131, y = 131, o = 1, a = 15 },
  [6] = { x = 120, y = 133, o = 0, a = 15 },
  [7] = { x = 126, y = 134, o = 3, a = 15 },
  [8] = { x = 123, y = 130, o = 2, a = 0, c = 2 },
  [9] = { x = 121, y = 130, o = 3, a = 15 },
  [10] = { x = 123, y = 122, o = 0, a = 14 },
  [11] = { x = 117, y = 132, o = 3, a = 15 },
  [12] = { x = 129, y = 122, o = 255, a = 14 },
  [13] = { x = 130, y = 122, o = 255, a = 15 },
  [14] = { x = 138, y = 127, o = 1, a = 15 },
  [15] = { x = 138, y = 134, o = 1, a = 15 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 3, 84, 84, 90 },
  [1] = { 2, 90, 90, 90 },
  [2] = { 0, 0, 0, 0 },
  [3] = { 2, 74, 90, 90 },
  [4] = { 1, 90, 90, 90 },
  [5] = { 0, 90, 90, 90 },
  [6] = { 0, 90, 90, 90 },
  [7] = { 3, 70, 85, 90 },
  [8] = { 2, 90, 90, 90 },
  [9] = { 2, 63, 90, 90 },
  [10] = { 3, 29, 24, 90 },
  [11] = { 1, 82, 82, 90 },
  [12] = { 1, 69, 90, 90 },
  [13] = { 0, 90, 90, 90 },
  [14] = { 0, 90, 90, 90 },
  [15] = { 3, 90, 90, 90 },
}
local TANKS = {
  [0] = { x = 119, y = 142, dir = 159, team = 1 },
  [1] = { x = 140, y = 125, dir = 177, team = 2 },
  [2] = { x = 136, y = 129, dir = 192, team = 2 },
  [3] = { x = 122, y = 135, dir = 159, team = 1 },
}
local P0 = { armour = 40, shells = 22, mines = 2, trees = 14 }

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
  if not A.first and rt >= 60 then
    A.first = tick
    g.say(3, SAY_FIRST)
  end
  if not A.sent and g.base(BASE + 1).armour < BASES[BASE][2] then
    A.sent = tick
    g.log(string.format("%s_ORDER +%d p0=(%d,%d) armour=%d shells=%d", TAG, rt, m0.mx, m0.my, m0.armour or -1, m0.shells or -1))
    g.say(3, SAY)
  end
  local ba = g.base(BASE + 1).armour
  if A.ba and ba < A.ba and A.sent and tick > A.sent then A.more = (A.more or 0) + 1 end
  A.ba = ba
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
  local d = A.hit and A.sent and A.hit - A.sent
  local s = string.format("order=%s pill hit after=%s more base hits=%s died=%s", rel(A.sent), tostring(d), tostring(A.more or 0), rel(A.died))
  local quick = d ~= nil and d <= QUICK
  if WANT == "bug" then return A.sent ~= nil and not quick, s end
  return quick, s
end
