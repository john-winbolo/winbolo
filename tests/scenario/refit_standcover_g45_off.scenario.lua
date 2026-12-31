-- refit_standcover_g45_off -- the blitz blocker as it was (the BEFORE run: BLITZ_BLOCKER_STANDING_COVER off).
-- REFIT pair refit_standcover_g45_off / refit_standcover_g45_on (2026-12-16).
--
-- Andrew, Dec 16 2026, on hvm19 g45 (proposal P1, "P1 sure"): the blitz
-- blocker ignores standing cover.
--
-- THE CASE, g45 p0 from brain 18350 (engine 36700). Pill #14 (125,138) is
-- neutral. p0 had just built own pill #6 at (125,141), on #14's south
-- return-fire line. At brain 18461 PT2 said "no new blocker, standing cover
-- wins" (have=15 need=15). At brain 18474 the blitz blocker still started a
-- blocker at (125,142), beside #6 on the same line, and built pill #2 there.
-- The blitz blocker (blitz_blocker.lua) never counts own pills or walls
-- already on the line. Later p1 built #3 at (125,140) the same way, and at
-- brain 24285 own #3 blocked p0's shot (BLITZ_GO_BLOCKED).
--
-- THE MAP, maps/refit_standcover_g45_off.map (the pair's maps are the same file), is g45's
-- whole field at engine 36904 (brain 18452) from the series' brainrec.btr
-- (debug series 20261216_142043_1_hvm19g45bcb_HELMp01_L, Bobs Country
-- Bunker, seed 12149145, HELM p0-1 vs MAST p2-3).
--
-- THE STATE (engine 36904): every pill's square, owner and armour; every
-- base's owner and stock. Pill #2 is in p0's tank, #3 in p1's, #8 and #9 in
-- p3's, #12 in p2's. No pill anger is set: every pill fires at the engine's
-- own calm rate. p0 (HELM GoalHunter, fresh brain) starts on (127,147) dir
-- 102, armour 40, shells 31, mines 2, trees 20, carrying
-- pill #2, builder in the tank (in g45 he was walking back from #6).
--
-- THE OTHER TANKS p1 (ours), p2 and p3 run the idle brain, never fire, are
-- put back on their square every tick and cannot die. Their builders are
-- refused every order; p0's builder works.
--
-- PASS (the script verdict), within RUN_END engine ticks of the start:
--   bug (refit_standcover_g45_off): p0 places a pill on a square next to own
--     pill #6 (125,141) (8-neighbour), on #14's south line.
--   fix (refit_standcover_g45_on): p0 places no pill next to #6, and p0 does
--     not die.
--
-- SETUP_NO_WATER is pinned off (cfg=SETUP_NO_WATER=false). That knob
-- (fcede69d6, Dec 16) moves p0's setup point, so the blitz blocker went to
-- (125,144) instead of (125,142) and no pill went down next to #6: the
-- case was not shown. With the knob off the blocker goes to (125,142) again.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=2200 bots=0 ai=yesfull gametype=open seed=12149145
-- GATE: print2=BLITZ_BLOCKER

local TOKENS = "cfg=TEST_FORCE_GOAL=attack_pill:125:138;cfg=BLITZ_BLOCKER_STANDING_COVER=false;cfg=SETUP_NO_WATER=false"
local WANT   = "bug"          -- "bug" or "fix"
local TAG    = "STANDCOVER"

local RUN_END = 1200          -- engine ticks after the start
local GOAL_PILL = 14               -- g45 pill #14 (125,138), neutral
local COVER = { x = 125, y = 141 } -- own pill #6, standing cover on #14's south line

-- g45 engine 36904. Index = g45 pill #. o = owner seat, 255 = neutral.
-- c = the seat carrying it.
local PILLS = {
  [0] = { x = 139, y = 123, o = 0, a = 15 },
  [1] = { x = 126, y = 146, o = 0, a = 15 },
  [2] = { x = 128, y = 147, o = 0, a = 0, c = 0 },
  [3] = { x = 131, y = 130, o = 1, a = 0, c = 1 },
  [4] = { x = 133, y = 124, o = 1, a = 14 },
  [5] = { x = 138, y = 118, o = 255, a = 15 },
  [6] = { x = 125, y = 141, o = 0, a = 15 },
  [7] = { x = 145, y = 144, o = 1, a = 15 },
  [8] = { x = 120, y = 102, o = 3, a = 0, c = 3 },
  [9] = { x = 118, y = 124, o = 3, a = 0, c = 3 },
  [10] = { x = 129, y = 122, o = 2, a = 15 },
  [11] = { x = 137, y = 106, o = 255, a = 15 },
  [12] = { x = 107, y = 141, o = 2, a = 0, c = 2 },
  [13] = { x = 107, y = 139, o = 2, a = 12 },
  [14] = { x = 125, y = 138, o = 255, a = 15 },
  [15] = { x = 101, y = 136, o = 2, a = 15 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 0, 60, 54, 90 },
  [1] = { 0, 90, 90, 90 },
  [2] = { 0, 90, 90, 90 },
  [3] = { 0, 90, 90, 90 },
  [4] = { 0, 90, 61, 90 },
  [5] = { 3, 90, 90, 90 },
  [6] = { 3, 90, 90, 90 },
  [7] = { 1, 90, 90, 90 },
  [8] = { 1, 90, 90, 90 },
  [9] = { 3, 90, 88, 90 },
  [10] = { 3, 76, 81, 90 },
  [11] = { 2, 90, 90, 90 },
  [12] = { 2, 63, 77, 90 },
  [13] = { 2, 90, 79, 90 },
  [14] = { 3, 38, 24, 90 },
  [15] = { 1, 90, 32, 90 },
}
local TANKS = {
  [0] = { x = 127, y = 147, dir = 102, team = 1 },
  [1] = { x = 140, y = 135, dir = 101, team = 1 },
  [2] = { x = 113, y = 138, dir = 47, team = 2 },
  [3] = { x = 114, y = 123, dir = 9, team = 2 },
}
local P0 = { armour = 40, shells = 31, mines = 2, trees = 20 }

local frame, phase, spawned = 0, "setup", {}
local A = { start = nil, pos = nil, hits = 0, dmg = 0, died = nil, kill = nil, pick = nil, parm = nil,
            placed = {}, bad = nil, intank = {} }

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

function on_choose_start(g, p) return (p % 4) + 1 end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" and n ~= 0 then return false end
  if kind == "tank" and n == 0 and phase ~= "run" then return false end
  return nil
end

-- Only p0's builder works (it builds the blocker). The held tanks' builders
-- are refused, as is p0's before the run starts.
function can_build(g, p, action, x, y, n)
  if p == 0 and phase == "run" then return nil end
  return false
end

-- on_tank_hit is not in the compat prelude's hook list, so it takes the
-- host's own arguments (no `game` first) and uses the global `game`.
function on_tank_hit(victim, attacker, cause, amount, pill, scripted)
  local g = game
  if victim ~= 0 or phase ~= "run" then return end
  local t = g.tank(0)
  A.hits = A.hits + 1
  A.dmg = A.dmg + (amount or 0)
  g.log(string.format("%s_HIT t=%d (+%s) pill=%s amount=%s armour=%s at=(%s,%s)", TAG, g.tick(),
    rel(g.tick()), tostring(pill and (pill - 1)), tostring(amount), tostring(t and t.armour),
    tostring(t and t.mx), tostring(t and t.my)))
end

function on_tank_killed(g, p, killer, cause, scripted)
  if phase ~= "run" or p ~= 0 or A.died then return end
  A.died = g.tick()
  g.log(string.format("%s_TANK_DIED t=%d (+%s) cause=%s", TAG, g.tick(), rel(g.tick()), tostring(cause)))
end

function on_pill_picked_up(g, n, p, scripted)
  if scripted or p ~= 0 or phase ~= "run" then return end
  g.log(string.format("%s_PICKUP t=%d (+%s) pill #%d", TAG, g.tick(), rel(g.tick()), n - 1))
  if n - 1 == GOAL_PILL and not A.pick then A.pick = g.tick() end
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
      if s.c ~= nil and g.tank(s.c) then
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

local function hold(g, p)
  local t, s = g.tank(p), TANKS[p]
  if t and not t.dead and (t.mx ~= s.x or t.my ~= s.y) then
    g.teleport(p, s.x, s.y, s.dir); g.set_speed(p, 0)
  end
end

-- p0's pills: a pill that leaves p0's tank and stands on the map is a
-- placement. Next to COVER (8-neighbour) is the bug.
local function track_pills(g, tick, rt)
  for i = 0, 15 do
    local p = g.pill(i + 1)
    if p then
      local was = A.intank[i]
      A.intank[i] = p.in_tank and p.owner == 0
      if was and not p.in_tank and p.owner == 0 then
        local adj = math.max(math.abs(p.x - COVER.x), math.abs(p.y - COVER.y)) <= 1
        A.placed[#A.placed + 1] = string.format("#%d(%d,%d)", i, p.x, p.y)
        g.log(string.format("%s_PLACED t=%d (+%d) pill #%d at (%d,%d) next_to_6=%s", TAG, tick, rt, i,
          p.x, p.y, tostring(adj)))
        if adj and not A.bad then A.bad = tick end
      end
    end
  end
end

function on_tick(g, tick)
  frame = frame + 1
  for _, p in ipairs({ 1, 2, 3 }) do
    if not spawned[p] and frame >= 2 * p then
      spawned[p] = true
      g.spawn_bot{ slot = p, name = "held p" .. p, brain = "idle", team = TANKS[p].team, start = (p % 4) + 1 }
    end
  end
  for _, p in ipairs({ 1, 2, 3 }) do if not g.tank(p) then return end end
  if phase == "setup" then
    if frame >= 20 then for _, p in ipairs({ 1, 2, 3 }) do hold(g, p) end end
    if frame == 30 then set_world(g) end
    if frame == 40 then
      spawned[0] = true
      local u, err = g.spawn_bot{ slot = 0, name = "HELM p0", team = 1, start = 1,
                                  init = g.init_tokens(TOKENS) }
      if u == nil then g.log(TAG .. " spawn_bot(p0) failed: " .. tostring(err)) end
      phase = "wait_p0"
    end
    return
  end
  for _, p in ipairs({ 1, 2, 3 }) do hold(g, p) end
  local m0 = g.tank(0)
  if not m0 then return end
  if phase == "wait_p0" then
    set_world(g)
    local s = TANKS[0]
    g.teleport(0, s.x, s.y, s.dir); g.set_speed(0, 0)
    g.set_stocks(0, P0)
    A.start = g.tick()
    for i = 0, 15 do
      local p = g.pill(i + 1)
      A.intank[i] = p and p.in_tank and p.owner == 0 or false
    end
    g.log(string.format("%s_START t=%d p0=(%d,%d) arm=%d sh=%d tr=%d want=%s", TAG, A.start, s.x, s.y,
      P0.armour, P0.shells, P0.trees, WANT))
    phase = "run"
    return
  end
  if phase ~= "run" then return end
  local rt = tick - A.start
  if not A.died and not m0.dead then
    local key = m0.mx * 256 + m0.my
    if key ~= A.pos then
      A.pos = key
      g.log(string.format("%s_POS +%d (%d,%d) arm=%d sh=%d", TAG, rt, m0.mx, m0.my, m0.armour, m0.shells))
    end
  end
  local gp = g.pill(GOAL_PILL + 1)
  local parm = gp and (gp.in_tank and -1 or gp.armour) or -2
  if parm ~= A.parm then
    A.parm = parm
    g.log(string.format("%s_PILL14 t=%d (+%d) armour=%d", TAG, tick, rt, parm))
    if parm == 0 and not A.kill then A.kill = tick end
  end
  track_pills(g, tick, rt)
  local done = rt >= RUN_END or (A.pick and tick - A.pick >= 200) or (A.died and tick - A.died >= 100)
  if done then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("bad=%s placed=%s kill=%s pick=%s died=%s hits=%d dmg=%d", rel(A.bad),
    (#A.placed > 0) and table.concat(A.placed, ",") or "-", rel(A.kill), rel(A.pick), rel(A.died),
    A.hits, A.dmg)
  g.log(string.format("%s_END t=%d (+%s)", TAG, g.tick(), rel(g.tick())))
  g.log(TAG .. "_RESULT " .. s)
  if WANT == "explore" then return true, "explore; " .. s end
  if WANT == "fix" then
    if A.bad then return false, "p0 placed a pill next to #6; " .. s end
    if A.died then return false, "p0 died; " .. s end
    return true, s
  end
  if not A.bad then return false, "no pill placed next to #6 (bug not shown); " .. s end
  return true, s
end
