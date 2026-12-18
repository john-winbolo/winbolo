-- refit_g29_refuel_floor_off -- the competing refuel cost as it was (REFUEL_COMPETE_FLOOR off, CAPTURE_CARRY_ENEMY off).
-- REFIT pair refit_g29_refuel_floor_off / refit_g29_refuel_floor (2026-12-18).
--
-- Andrew, Dec 18 2026, on hvm20 r01_g29_oil p0 (HELM) brain 3350: two dead
-- pills dropped next to p0, and p0 drove 15 squares to a base instead.
--
-- THE CASE, g29 p0 (HELM). At brain 3280 (engine 6560) p0 on (110,124)
-- kills MAST p3. p3 carried pills #1 and #7; they drop dead on (111,128)
-- and (111,127), 3-4 squares from p0. p0 has armour 5, shells 5, no pills
-- aboard, and no enemy tank near (p3 respawns at brain 3538). At the 3350
-- replan the capture costs 8 (2-pill cluster, free, wsim 0 damage), but
-- refuel_at_base base #15 (115,109) competes at -11.0 (74 x 0.10 critical
-- urgency - 18.4 deficit bonus) and wins. p0 drives to the base; MAST has
-- the pills back by about brain 6000.
--
-- THE MAP, maps/refit_g29_refuel_floor_off.map (the pair's maps are the same
-- file), is g29's whole field (DH Oil Rig Corners, seed 12149129, HELM p0-1
-- vs MAST p2-3) at engine 6600 (brain 3300) from the brain recording
-- (debug series 20261218_074756_1, part 1). Its terrain midpoint is already
-- (126,126), so mapRead does not shift it: the squares here are the game's.
--
-- THE STATE (engine 6600, 40 engine ticks after the kill): every pill's
-- square, owner and armour; every base's owner and stock. No pill anger is
-- set. p0 (HELM GoalHunter, fresh brain) starts on its g29 square (110,124)
-- with its g29 stocks (armour 5, shells 5, mines 0, trees 18), builder in
-- the tank.
--
-- WHY THE DROP IS STAGED. In g29 refuel was already p0's goal when the
-- 3350 replan priced it at -11.0 against the capture at 8: it won at 3281,
-- when a shell still in the air made the capture look lethal (wsim 5 dmg
-- at armour 5). A goal that is not the current one pays the type-switch
-- price, so a straight copy with the pills already dead on the map makes
-- the capture the first goal and refuel never competes at -11 (first try,
-- seed 12149129: p0 took both pills in both twins). So, as at g29 brain
-- 6400, p3 carries #1 and #7. p0 sees no dead pill near, picks refuel and
-- sets off. Once p0 has left its start square on that goal (RUN +20 at
-- the earliest, +600 at the latest) the script drops both pills dead on
-- their g29 squares (111,128) and (111,127), 3-5 squares from p0, as p3's
-- death did. The kill itself
-- is not staged: a fresh brain cannot be made to fight p3 the same way.
--
-- PILL #0 IS OFF THE MAP. In g29 #0 lay dead and neutral on (124,113), 14
-- squares away; at the 3350 replan it was not in p0's pool (its route was
-- priced lethal). A fresh brain takes it as its first goal (second try:
-- capture #0 first, so refuel again paid the type-switch price and the
-- capture of #1/#7 won in the off twin). game.remove_pill takes it away.
--
-- THE STAGING (each one is needed and named here):
--   * p1 (ours), p2 and p3 run the idle brain, never fire, are put back on
--     their square every tick and cannot die. Their builders are refused
--     every order. p1 and p2 stand on their g29 squares. p3 was dead in
--     g29 until brain 3538; it stands on (138,142), the far corner, out of
--     the play, in place of "dead", and carries #1 and #7 until the drop.
--   * the drop: game.drop_pill(3, n, x, y) on the g29 squares, armour 0.
--   * pill #0 removed (game.remove_pill), see above.
--   * off only: cfg REFUEL_COMPETE_FLOOR=false and CAPTURE_CARRY_ENEMY=false
--     (the two knobs of the fix).
--
-- PASS (the script verdict), within RUN_END engine ticks of the start:
--   Both files check WANT fix (below). The off twin is marked
--   expect=fail: the bug is that p0 reaches a base square, or goes FAR
--   squares (Chebyshev) from the nearer dead pill, before it captures both.
--   on (WANT fix): p0 captures both dead pills before it reaches a base
--     square or goes FAR squares from them.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=7000 bots=0 ai=yesfull gametype=open seed=12149129
-- GATE: print2=REFUEL_SHAPE
-- GATE: print2_not=REFUEL_COMPETE_FLOOR\st=
-- GATE: expect=fail the refuel cost as it was, kept to show the bug; repaid by REFUEL_COMPETE_FLOOR

local TOKENS = "cfg=REFUEL_COMPETE_FLOOR=false;cfg=CAPTURE_CARRY_ENEMY=false"
local WANT   = "fix"          -- "bug", "fix" or "explore"
local TAG    = "G29RF"

local RUN_END = 5000          -- engine ticks after the start
local FAR     = 9             -- squares (Chebyshev) from the nearer dead pill

-- g29 engine 6600. Index = g29 pill #. o = owner seat, 255 = neutral.
-- c = the seat carrying it until the drop (x, y = where it drops).
local PILLS = {
  [0] = { x = 124, y = 113, o = 255, a = 0, gone = true },
  [1] = { x = 111, y = 128, o = 3, a = 0, c = 3 },
  [2] = { x = 128, y = 113, o = 255, a = 3 },
  [3] = { x = 139, y = 124, o = 255, a = 15 },
  [4] = { x = 124, y = 139, o = 255, a = 14 },
  [5] = { x = 139, y = 128, o = 255, a = 14 },
  [6] = { x = 128, y = 139, o = 255, a = 15 },
  [7] = { x = 111, y = 127, o = 3, a = 0, c = 3 },
  [8] = { x = 123, y = 130, o = 255, a = 13 },
  [9] = { x = 122, y = 130, o = 255, a = 13 },
  [10] = { x = 123, y = 122, o = 255, a = 15 },
  [11] = { x = 122, y = 122, o = 255, a = 14 },
  [12] = { x = 129, y = 122, o = 255, a = 15 },
  [13] = { x = 130, y = 122, o = 255, a = 15 },
  [14] = { x = 129, y = 130, o = 255, a = 14 },
  [15] = { x = 130, y = 130, o = 255, a = 15 },
}
local TARGETS = { 1, 7 }      -- the two dead pills p3 dropped
local BASES = {   -- owner seat, armour, shells, mines, square
  [0] = { 1, 90, 90, 90, 115, 122 },
  [1] = { 3, 90, 90, 90, 115, 130 },
  [2] = { 2, 90, 90, 90, 122, 137 },
  [3] = { 2, 90, 90, 90, 130, 137 },
  [4] = { 2, 90, 90, 90, 137, 130 },
  [5] = { 0, 90, 90, 90, 137, 122 },
  [6] = { 0, 90, 90, 90, 130, 115 },
  [7] = { 1, 90, 90, 90, 122, 115 },
  [8] = { 3, 63, 85, 90, 109, 137 },
  [9] = { 3, 58, 75, 84, 115, 143 },
  [10] = { 1, 90, 61, 90, 109, 115 },
  [11] = { 2, 90, 90, 90, 137, 143 },
  [12] = { 2, 90, 90, 90, 143, 137 },
  [13] = { 0, 90, 90, 90, 143, 115 },
  [14] = { 0, 90, 90, 90, 137, 109 },
  [15] = { 1, 69, 90, 90, 115, 109 },
}
local TANKS = {
  [0] = { x = 110, y = 124, dir = 87, team = 1 },
  [1] = { x = 121, y = 111, dir = 63, team = 1 },
  [2] = { x = 137, y = 143, dir = 163, team = 2 },
  [3] = { x = 138, y = 142, dir = 0, team = 2 },
}
local STOCKS0 = { armour = 5, shells = 5, mines = 0, trees = 18 }   -- p0 ENGINE_DUMP t=3300

local frame, phase, spawned = 0, "setup", {}
local A = { start = nil, pos = nil, got = {}, ngot = 0, base = nil, far = nil, both = nil,
            died = nil, arm0 = nil, armup = nil, drop = nil }
local DROP_FIRST  = 20        -- engine ticks after the start
local DROP_LATEST = 600

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

function on_choose_start(g, p) return (p % 4) + 1 end

function can_die(g, kind, n, killer, cause, pill)
  if phase ~= "run" then
    if kind == "tank" or kind == "builder" then return false end
    return nil
  end
  if kind == "tank" and n ~= 0 then return false end
  return nil
end

-- The held tanks' builders get no order; p0's builder works.
function can_build(g, p, action, x, y, n)
  if p == 0 then return nil end
  return false
end

function on_tank_killed(g, p, killer, cause, scripted)
  if phase ~= "run" then return end
  g.log(string.format("%s_TANK_DIED t=%d (+%s) p%d killer=%s cause=%s", TAG, g.tick(), rel(g.tick()),
    p, tostring(killer), tostring(cause)))
  if p == 0 and not A.died then A.died = g.tick() end
end

function on_pill_picked_up(g, n, p, scripted)
  if scripted or phase ~= "run" then return end
  local id = n - 1
  g.log(string.format("%s_PICKUP t=%d (+%s) #%d by p%d", TAG, g.tick(), rel(g.tick()), id, p))
  if p == 0 then
    for _, t in ipairs(TARGETS) do
      if t == id and not A.got[id] then
        A.got[id] = g.tick(); A.ngot = A.ngot + 1
        if A.ngot == #TARGETS then A.both = g.tick() end
      end
    end
  end
end

local function set_world(g)
  for i = 0, 15 do
    local s, n = PILLS[i], i + 1
    local cur = g.pill(n)
    if s.gone then
      if cur then
        local ok, e = g.remove_pill(n)
        if not ok then g.log(TAG .. " remove_pill #" .. i .. " refused: " .. tostring(e)) end
      end
    elseif not (cur and cur.in_tank) then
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

local function hold(g, p)
  local t, s = g.tank(p), TANKS[p]
  if t and not t.dead and (t.mx ~= s.x or t.my ~= s.y) then
    g.teleport(p, s.x, s.y, s.dir); g.set_speed(p, 0)
  end
end

-- p3's two pills fall dead on their g29 squares.
local function drop(g, rt, m0)
  for _, t in ipairs(TARGETS) do
    local s, n = PILLS[t], t + 1
    local ok, e = g.drop_pill(s.c, n, s.x, s.y)
    if not ok then g.log(TAG .. " drop_pill #" .. t .. " refused: " .. tostring(e)) end
    g.set_pill_armour(n, s.a)
    local pl = g.pill(n)
    g.log(string.format("%s_DROP t=%d (+%d) #%d at=(%s,%s) owner=%s armour=%s in_tank=%s", TAG, g.tick(), rt, t,
      tostring(pl and pl.x), tostring(pl and pl.y), tostring(pl and pl.owner), tostring(pl and pl.armour),
      tostring(pl and pl.in_tank)))
  end
  A.drop = g.tick()
  g.log(string.format("%s_DROPPED t=%d (+%d) p0=(%d,%d) arm=%d sh=%d", TAG, A.drop, rt, m0.mx, m0.my,
    m0.armour, m0.shells))
end

-- The nearer of the two dead pills still on the map (Chebyshev).
local function pill_dist(mx, my)
  if not A.drop then return 0 end
  local best
  for _, t in ipairs(TARGETS) do
    if not A.got[t] then
      local s = PILLS[t]
      local d = math.max(math.abs(mx - s.x), math.abs(my - s.y))
      if not best or d < best then best = d end
    end
  end
  return best or 0
end

local function on_base(mx, my)
  for i = 0, 15 do
    local b = BASES[i]
    if b[5] == mx and b[6] == my then return i end
  end
  return nil
end

local HELD = { 1, 2, 3 }

function on_tick(g, tick)
  frame = frame + 1
  for _, p in ipairs(HELD) do
    if not spawned[p] and frame >= 2 * p then
      spawned[p] = true
      g.spawn_bot{ slot = p, name = "held p" .. p, brain = "idle", team = TANKS[p].team, start = (p % 4) + 1 }
    end
  end
  for _, p in ipairs(HELD) do if not g.tank(p) then return end end
  if phase == "setup" then
    if frame >= 20 then for _, p in ipairs(HELD) do hold(g, p) end end
    if frame == 30 then set_world(g) end
    if frame == 40 then
      local u, err = g.spawn_bot{ slot = 0, name = "HELM p0", team = 1, start = 1,
                                  init = g.init_tokens(TOKENS) }
      if u == nil then g.log(TAG .. " spawn_bot(p0) failed: " .. tostring(err)) end
      phase = "wait"
    end
    return
  end
  for _, p in ipairs(HELD) do hold(g, p) end
  local m0 = g.tank(0)
  if not m0 then return end
  if phase == "wait" then
    set_world(g)
    local s = TANKS[0]
    g.teleport(0, s.x, s.y, s.dir); g.set_speed(0, 0)
    g.set_stocks(0, STOCKS0)
    A.start = g.tick()
    g.log(string.format("%s_START t=%d p0=(%d,%d) arm=%d sh=%d want=%s tokens=%s", TAG, A.start,
      s.x, s.y, STOCKS0.armour, STOCKS0.shells, WANT, TOKENS))
    phase = "run"
    return
  end
  if phase ~= "run" then return end
  local rt = tick - A.start
  if not m0.dead then
    local key = m0.mx * 256 + m0.my
    if key ~= A.pos then
      A.pos = key
      g.log(string.format("%s_POS +%d p0=(%d,%d) arm=%d sh=%d got=%d pilld=%d", TAG, rt, m0.mx, m0.my,
        m0.armour, m0.shells, A.ngot, pill_dist(m0.mx, m0.my)))
    end
    if not A.drop and (rt >= DROP_LATEST or (rt >= DROP_FIRST and (m0.mx ~= TANKS[0].x or m0.my ~= TANKS[0].y))) then
      drop(g, rt, m0)
    end
    if A.drop and not A.both then
      local bi = on_base(m0.mx, m0.my)
      if bi and not A.base then
        A.base = tick
        g.log(string.format("%s_ON_BASE t=%d (+%d) base#%d at=(%d,%d) got=%d", TAG, tick, rt, bi, m0.mx, m0.my, A.ngot))
      end
      if not A.far and pill_dist(m0.mx, m0.my) >= FAR then
        A.far = tick
        g.log(string.format("%s_FAR t=%d (+%d) at=(%d,%d) pilld=%d got=%d", TAG, tick, rt, m0.mx, m0.my,
          pill_dist(m0.mx, m0.my), A.ngot))
      end
    end
    if A.arm0 == nil then A.arm0 = m0.armour end
    if not A.armup and m0.armour > A.arm0 then
      A.armup = tick
      g.log(string.format("%s_REFUELLED t=%d (+%d) at=(%d,%d) arm=%d got=%d", TAG, tick, rt, m0.mx, m0.my, m0.armour, A.ngot))
    end
  end
  -- End: both captured (+300 to show it), or the base reached with armour
  -- going up (+600 to show the refuel), or p0 died, or RUN_END.
  local done = rt >= RUN_END or (A.both and tick - A.both >= 300)
               or (A.armup and tick - A.armup >= 600) or (A.died and tick - A.died >= 200)
  if done then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local first_off = A.base or A.far
  if A.base and A.far then first_off = math.min(A.base, A.far) end
  local s = string.format("drop=%s got=%d [#1 %s #7 %s] both=%s on_base=%s far=%s refuelled=%s died=%s",
    rel(A.drop), A.ngot, rel(A.got[1]), rel(A.got[7]), rel(A.both), rel(A.base), rel(A.far), rel(A.armup), rel(A.died))
  g.log(string.format("%s_END t=%d (+%s)", TAG, g.tick(), rel(g.tick())))
  g.log(TAG .. "_RESULT " .. s)
  local fixed = A.both ~= nil and (first_off == nil or A.both <= first_off)
  if WANT == "bug" then
    return not fixed and first_off ~= nil,
      (not fixed and first_off and "left the dead pills for a base (the bug shows): " or "no bug: ") .. s
  end
  return fixed, s
end
