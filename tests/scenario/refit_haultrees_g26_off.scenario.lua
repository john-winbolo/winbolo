-- refit_haultrees_g26_off -- HELM with HAUL_NO_TREES=false: expected to show the bug;
--   p0 carries 4 pills with 1 tree, drives at MAST to capture a base, and dies.
-- REFIT pair refit_haultrees_g26_off / refit_haultrees_g26_on (2026-12-20).
--
-- Andrew, Dec 20 2026, on hvm22 r02_g26_oil (seed 12149226, HELM p0-1 vs
-- MAST p2-3, DH-Oil Rig Corners): p0 had only 1 tree, so it could not place
-- any of its 4 pills (a pill costs 4 trees), yet it drove at an enemy tank
-- to capture a base. It died and MAST took all 4 pills.
--
-- THE CASE, g26 p0 (HELM). From brain 105080 p0 has 1 tree (HAUL_LOW_TREES
-- need=4). By engine 210800 it carries pills #1, #10, #12, #14 (brain
-- numbers; 2, 11, 13, 15 in the Log Viewer). At brain 105314 (engine
-- ~210628) it picks capture_base on (137,109) and drives north. MAST p2,
-- on (133,110), hits it twice near (137,113) (armour 30 -> 15); p0 refuels
-- on its base (143,115), capture_base wins again at brain 105909, MAST p3
-- comes east along row 111 and hits p0 6 times (engine 212054-212236); p0
-- dies on (135,113) at engine 212278 and MAST picks up all 4 pills.
--
-- THE START, engine 211000 (brain 105500): p0 on (137,117) with 4 pills,
-- 1 tree and armour 30, on its capture_base drive; p2 on (133,110), 7
-- squares ahead. Earlier starts were tried: from 210600, 210800 and 210900
-- p0 makes the same capture_base pick, but the fresh MAST brains go west
-- (p2 repositions its ally's pill #13 or repairs pills) and never meet p0.
-- From 211000 p2 meets p0 at once, as in g26. So this arena stages g26's
-- first fight (p2); in g26 p0 lived through it on armour 15 and died in the
-- second (p3). The play is the same: 4 pills, 1 tree, capture_base into
-- an enemy tank.
--
-- THE MAP, maps/refit_haultrees_g26_off.map (the pair's maps are the same
-- file), is g26's whole field at engine 211000 (brain 105500) from the
-- series' brainrec.btr (debug series 20261219_112125_1_hvm22_r02_g26_oil_LOSS,
-- part 21). It is p0's view of the terrain: enemy mines it could not see
-- are not in it.
--
-- THE STATE (engine 211000, from the .wbv via Log Viewer -dump): every
-- pill's square, owner and armour; the pills in tanks (p0: #1, #10, #12,
-- #14; p1: #0); every base's owner and stock; all 4 tanks' squares,
-- headings and stocks. No pill anger, health or damage is scripted.
-- One stock differs from g26: p0 starts with armour 15, not 30. With learned
-- goals on (the default bot) and armour 30, p0 takes the same capture_base
-- pick but gets away to its base, so the off side does not die. Armour 15 is
-- what p0 had in g26 after p2's two hits.
--
-- THE TANKS: all four run the real brain, fresh, from their g26 squares.
-- p0 and p1 are HELM (no tokens); p2 and p3 are MAST (preset=mast), on
-- g26's teams (p0+p1, p2+p3). Nothing is held and nothing is scripted
-- after the start.
--
-- PASS (the script verdict), within RUN_END engine ticks of the start:
--   off (WANT bug): p0 dies with 1 or more pills in its tank.
--   on  (WANT fix): p0 does not die with pills in its tank.
-- The pair differs only in TOKENS/WANT: off runs cfg=HAUL_NO_TREES=false,
-- on runs the HELM default (HAUL_NO_TREES = true).
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=6000 bots=0 ai=yesfull gametype=tournament seed=42

local TOKENS = "cfg=HAUL_NO_TREES=false"
local ENEMY  = "preset=mast"
local WANT   = "bug"          -- "bug" or "fix"
local TAG    = "HAULTREES"

local RUN_END = 5500          -- engine ticks after the start (55 s)
local AFTER   = 600           -- engine ticks to run on after p0 dies (MAST picks up the pills)

-- g26 engine 211000. Index = brain pill # (Log Viewer # - 1). o = owner seat,
-- 255 = neutral. c = the seat carrying it.
local PILLS = {
  [0] = { x = 141, y = 135, o = 1, a = 0, c = 1 },
  [1] = { x = 126, y = 113, o = 0, a = 0, c = 0 },
  [2] = { x = 143, y = 132, o = 0, a = 15 },
  [3] = { x = 128, y = 140, o = 2, a = 15 },
  [4] = { x = 120, y = 117, o = 3, a = 14 },
  [5] = { x = 131, y = 123, o = 0, a = 14 },
  [6] = { x = 139, y = 131, o = 1, a = 15 },
  [7] = { x = 122, y = 108, o = 2, a = 15 },
  [8] = { x = 138, y = 126, o = 1, a = 15 },
  [9] = { x = 122, y = 138, o = 2, a = 2 },
  [10] = { x = 128, y = 126, o = 0, a = 0, c = 0 },
  [11] = { x = 137, y = 120, o = 0, a = 15 },
  [12] = { x = 136, y = 114, o = 0, a = 0, c = 0 },
  [13] = { x = 124, y = 113, o = 3, a = 15 },
  [14] = { x = 131, y = 125, o = 0, a = 0, c = 0 },
  [15] = { x = 128, y = 120, o = 1, a = 15 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 3, 28, 16, 32 },
  [1] = { 3, 58, 66, 90 },
  [2] = { 2, 90, 73, 90 },
  [3] = { 2, 90, 87, 90 },
  [4] = { 0, 90, 90, 90 },
  [5] = { 1, 57, 19, 90 },
  [6] = { 0, 90, 16, 90 },
  [7] = { 3, 24, 24, 24 },
  [8] = { 3, 90, 90, 90 },
  [9] = { 3, 90, 90, 90 },
  [10] = { 2, 18, 28, 28 },
  [11] = { 3, 36, 63, 90 },
  [12] = { 2, 56, 54, 90 },
  [13] = { 0, 43, 8, 90 },
  [14] = { 3, 4, 4, 4 },
  [15] = { 2, 21, 17, 35 },
}
local TANKS = {
  [0] = { x = 137, y = 117, dir = 4, team = 1 },
  [1] = { x = 137, y = 130, dir = 55, team = 1 },
  [2] = { x = 133, y = 110, dir = 55, team = 2 },
  [3] = { x = 109, y = 115, dir = 227, team = 2 },
}
local STOCKS = {
  [0] = { armour = 15, shells = 16, mines = 31, trees = 1 },
  [1] = { armour = 35, shells = 5, mines = 3, trees = 0 },
  [2] = { armour = 35, shells = 29, mines = 25, trees = 7 },
  [3] = { armour = 30, shells = 23, mines = 24, trees = 20 },
}

local ALL = { 0, 1, 2, 3 }

local frame, phase = 0, "setup"
local A = { start = nil, pos = nil, hits = 0, died = nil, killer = nil, carry = 0, carry_at_death = nil,
            picks = {}, places = 0 }

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

function on_choose_start(g, p) return (p % 4) + 1 end

function can_die(g, kind, n, killer, cause, pill)
  if phase ~= "run" and (kind == "tank" or kind == "builder") then return false end
  return nil
end

function can_build(g, p, action, x, y, n)
  if phase ~= "run" then return false end
  if p == 0 then
    g.log(string.format("%s_BUILD t=%d (+%s) p0 %s (%d,%d)", TAG, g.tick(), rel(g.tick()), tostring(action), x, y))
  end
  return nil
end

local function carry_of(g, p)
  local n = 0
  for i = 1, 16 do
    local pl = g.pill(i)
    if pl and pl.in_tank and pl.owner == p then n = n + 1 end
  end
  return n
end

function on_tank_hit(victim, attacker, cause, amount, pill, scripted)
  local g = game
  if victim ~= 0 or phase ~= "run" then return end
  local t = g.tank(0)
  A.hits = A.hits + 1
  g.log(string.format("%s_HIT t=%d (+%s) by=%s pill=%s amount=%s armour=%s at=(%s,%s) carry=%d", TAG, g.tick(),
    rel(g.tick()), tostring(attacker), tostring(pill and (pill - 1)), tostring(amount),
    tostring(t and t.armour), tostring(t and t.mx), tostring(t and t.my), A.carry))
end

function on_tank_killed(g, p, killer, cause, scripted)
  if phase ~= "run" then return end
  g.log(string.format("%s_TANK_DIED t=%d (+%s) p%d killer=%s cause=%s", TAG, g.tick(), rel(g.tick()),
    p, tostring(killer), tostring(cause)))
  if p == 0 and not A.died then
    A.died, A.killer, A.carry_at_death = g.tick(), killer, A.carry
    g.log(string.format("%s_P0_DIED t=%d (+%s) killer=%s carry=%d", TAG, g.tick(), rel(g.tick()),
      tostring(killer), A.carry))
  end
end

function on_pill_placed(g, n, p, armour, scripted)
  if phase ~= "run" then return end
  local t = g.tank(p)
  local dropped = (t == nil) or t.dead or t.armour == 0   -- a tank's death drops its pills
  g.log(string.format("%s_PILL_%s t=%d (+%s) #%d by p%d", TAG, dropped and "DROPPED" or "PLACED", g.tick(),
    rel(g.tick()), n - 1, p))
  if p == 0 and not dropped then A.places = A.places + 1 end
end

function on_pill_picked_up(g, n, p, scripted)
  if scripted or phase ~= "run" then return end
  g.log(string.format("%s_PICKUP t=%d (+%s) #%d by p%d", TAG, g.tick(), rel(g.tick()), n - 1, p))
  if A.died and p >= 2 then A.picks[#A.picks + 1] = string.format("#%d>p%d", n - 1, p) end
end

local function set_world(g)
  for i = 0, 15 do
    local s, n = PILLS[i], i + 1
    local cur = g.pill(n)
    if not (cur and cur.in_tank) then
      g.move_pill(n, s.x, s.y)
      local ok, e
      if s.o == 255 then ok, e = g.set_pill_owner(n) else ok, e = g.set_pill_owner(n, s.o) end
      if not ok then g.log(TAG .. " set_pill_owner #" .. i .. " refused: " .. tostring(e)) end
      g.set_pill_armour(n, s.a)
      if s.c ~= nil then
        local ok2, e2 = g.give_pill(s.c, n)
        if not ok2 then g.log(TAG .. " give_pill #" .. i .. " refused: " .. tostring(e2)) end
      end
    end
  end
  for i = 0, 15 do
    local b = BASES[i]
    g.set_base_owner(i + 1, b[1], true)
    g.set_base_stock(i + 1, b[2], b[3], b[4])
  end
end

function on_tick(g, tick)
  frame = frame + 1
  -- g26's sides: p0, p1 allied (team 1), p2, p3 allied (team 2). A spawned
  -- bot starts on a team of its own, so the teams are set every frame.
  if frame <= 400 then
    for _, p in ipairs(ALL) do if g.tank(p) then g.set_team(p, TANKS[p].team) end end
  end
  if phase == "setup" then
    if frame == 30 then set_world(g) end
    if frame == 40 then
      for _, p in ipairs(ALL) do
        local mast = p >= 2
        local u, err = g.spawn_bot{ slot = p, name = (mast and "MAST p" or "HELM p") .. p, team = TANKS[p].team,
                                    start = (p % 4) + 1, init = g.init_tokens(mast and ENEMY or TOKENS) }
        if u == nil then g.log(TAG .. " spawn_bot(p" .. p .. ") failed: " .. tostring(err)) end
      end
      phase = "wait"
    end
    return
  end
  if phase == "wait" then
    for _, p in ipairs(ALL) do if not g.tank(p) then return end end
    set_world(g)
    for _, p in ipairs(ALL) do
      local s = TANKS[p]
      g.teleport(p, s.x, s.y, s.dir); g.set_speed(p, 0); g.set_boat(p, false)
      g.set_stocks(p, STOCKS[p])
    end
    A.start = g.tick()
    A.carry = carry_of(g, 0)
    g.log(string.format("%s_START t=%d p0=(%d,%d) carry=%d want=%s tokens=%s", TAG, A.start,
      TANKS[0].x, TANKS[0].y, A.carry, WANT, TOKENS))
    phase = "run"
    return
  end
  if phase ~= "run" then return end
  local rt = tick - A.start
  local m0 = g.tank(0)
  if m0 and not m0.dead and not A.died then
    A.carry = carry_of(g, 0)
    local key = m0.mx * 256 + m0.my
    if key ~= A.pos then
      A.pos = key
      local m2, m3 = g.tank(2), g.tank(3)
      g.log(string.format("%s_POS +%d p0=(%d,%d) arm=%d sh=%d tr=%d carry=%d p2=(%s,%s) p3=(%s,%s)", TAG, rt,
        m0.mx, m0.my, m0.armour, m0.shells, m0.trees, A.carry, tostring(m2 and m2.mx), tostring(m2 and m2.my),
        tostring(m3 and m3.mx), tostring(m3 and m3.my)))
    end
  end
  local done = rt >= RUN_END or (A.died and tick - A.died >= AFTER)
  if done then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local m0 = g.tank(0)
  local s = string.format("p0_died=%s killer=%s carry_at_death=%s hits=%d placed=%d mast_picks=%s",
    rel(A.died), tostring(A.killer), tostring(A.carry_at_death), A.hits, A.places,
    (#A.picks > 0) and table.concat(A.picks, ",") or "-")
  -- A separate line: the gate drops a log line past its length cap.
  g.log(string.format("%s_P0_END carry=%s trees=%s armour=%s at=(%s,%s)", TAG,
    A.died and "-" or tostring(A.carry), tostring(m0 and m0.trees), tostring(m0 and m0.armour),
    tostring(m0 and m0.mx), tostring(m0 and m0.my)))
  g.log(string.format("%s_END t=%d (+%s)", TAG, g.tick(), rel(g.tick())))
  g.log(TAG .. "_RESULT " .. s)
  local bug = A.died ~= nil and (A.carry_at_death or 0) >= 1
  if WANT == "bug" then
    return bug, (bug and "p0 died with pills aboard (the bug shows): " or "p0 did not die with pills: ") .. s
  end
  return not bug, s
end
