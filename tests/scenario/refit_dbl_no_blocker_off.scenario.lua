-- refit_dbl_no_blocker_off -- PT2_DBL_NEED_BLOCKER off (the old rule): expected to fail, the
--   double take fires with no blocker.
-- REFIT pair refit_dbl_no_blocker_off / refit_dbl_no_blocker (2026-12-18).
--
-- Andrew, Dec 18 2026, on hvm20 g29 part 4, HELM bot1, pill take #8 with
-- the chain 8-9: "A double take needs a blocker. If there's no blocker
-- built, or no blocker used from a wall or ally pill already placed, it
-- should abort." And: "Dropping the build was the right call. The wrong
-- call is doing a double take with no blocker."
--
-- THE CASE, g29 brain 16954 to 17506 (engine 33908 to 35012). p1 (HELM)
-- carries pill #10 and 11 trees. It plans a double take of the neutral
-- pills #8 (123,130) and #9 (122,130) from the standoff point
-- (117.75,126.17). The plan has two blocker builds, (119,128) and (116,126);
-- MAST pill #7 (113,127) also reaches the standoff point. At brain 17279 p1
-- waits on its hold point (115,124); the builder-safety check drops both
-- builds (PT2_START ... builder unsafe (pill #shell shell at +11t hits
-- (115,125)) -> skip). p1 then fires the double take with no blocker.
--
-- THE MAP, maps/refit_dbl_no_blocker_off.map (the pair's maps are the same file), is g29's
-- whole field at engine 33900 (brain 16950) from the series' brainrec.btr
-- (debug series 20261218_074756_1 part 4, DH-Oil Rig Corners, seed
-- 12149129, HELM p0-1 vs MAST p2-3). Engine 33900 is the first state with
-- the pills as they are at the event: at engine 31560 p1 had not yet picked
-- up pill #10.
--
-- THE STATE (engine 33900): every pill's square, owner and armour; every
-- base's owner and stock; the carried pills (#10 in p1, #15 in p3). No pill
-- anger, health or damage is scripted after the start: the pills fire at
-- the engine's own rate. p1 (HELM GoalHunter, fresh brain) starts on
-- (118,120) dir 160 (g29 p1 passed (118,120) at brain 17160), armour
-- 40, shells 27, mines 37, trees 11, builder in the tank.
--
-- STAGING (REFIT rule 7, Andrew's yes for a pinned goal and plan):
--  - cfg=TEST_FORCE_GOAL=attack_pill:123:130 pins p1's goal to #8 (a
--    double take on #8's chain obeys it too).
--  - cfg=TEST_FORCE_PT2_DEG=123:130:307 pins v2's plan to start pill #8 and
--    the ring point at 307 deg (g29's standoff point). The pin lets go once
--    the brain bans an angle (a dropped plan); then p1 plans by itself.
--  - p2 (MAST) is a real enemy tank on (115,132), facing north, sight 14,
--    brain tests/brains/fire_north_max_sight.lua. It has no shells until p1
--    comes within FIRE_NEAR squares of (115,124); then it gets SHOOT_SHELLS
--    shells and fires them up column 115 (they burst on (115,125)). g29 had
--    an enemy tank there (SOAK_DECIDE SWERVE (enemy_tank)). Note: the
--    builder-safety check counts only pill shells in flight (owner 255), so
--    in this arena the builds are dropped for #7's next shells; p2 adds the
--    enemy-tank danger on the builder's trip (BUILDER_TRIP_RACE -> refuse).
--  - p0 (ours) and p3 run the idle brain and never fire. p0, p2 and p3 are
--    put back on their square every tick and cannot die. p1's builder
--    works; every other builder order is refused.
--
-- THE CHECK (script verdict), within RUN_END engine ticks of the start.
-- At each hit on #8 or #9 (their armour goes down; only p1 fires), every
-- live pill that is not ours and is in range of p1's tank (8.5 squares,
-- shadow.PILL_FIRE_LEN) must have a blocker on its line to the tank: a
-- wall or half wall (wall_shots > 0), or a live pill (ours: a blocker; a
-- hostile one: it takes the shells, v2's link cover). A hit with a pill
-- left bare is a bare shot.
-- Only a DOUBLE take needs a blocker, so bare shots at one pill alone are
-- counted but do not fail the run: after the abort p1 may take #8 as a single
-- take. A bare double take = bare shots that hit #8 and #9 within DBL_WINDOW
-- engine ticks of each other.
--   PASS: no bare double take, and p1 is alive at the end.
--   refit_dbl_no_blocker_off (PT2_DBL_NEED_BLOCKER=false, the old rule) is
--   expected to fail: p1 fires the double take with no blocker (#7 and #9
--   bare), and #7 and #9 kill p1. The run ends BARE_TAIL engine ticks after
--   the bare double take.
--   refit_dbl_no_blocker (HELM defaults) must pass, and log
--   PT2_DBL_NO_BLOCKER (gate print2).
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=5000 bots=0 ai=yesfull gametype=open seed=12149129
-- GATE: expect=fail PT2_DBL_NEED_BLOCKER=false (the old rule): p1 fires the double take with no blocker
-- GATE: print2_not=PT2_DBL_NO_BLOCKER

local TOKENS = "cfg=TEST_FORCE_GOAL=attack_pill:123:130;cfg=TEST_FORCE_PT2_DEG=123:130:307;cfg=PT2_DBL_NEED_BLOCKER=false"
local TAG    = "DBLNB"

local RUN_END = 4000          -- engine ticks after the start
local BARE_TAIL = 1500      -- engine ticks the run goes on after a bare double take (to see p1 die)
local DBL_WINDOW = 500      -- bare hits on #8 and #9 this close together (engine ticks) = one double take
-- Warm-up: p1 is held on its start square for WARM engine ticks, so its
-- brain has time to plan the double takes (the g29 brain had them planned
-- before tick 16950). Nothing changes a pill in the warm-up.
local WARM = 0
local CHAIN   = { 8, 9 }           -- g29 pill numbers
local RANGE   = 8.5 * 256          -- shadow.PILL_FIRE_LEN, world units
local OURS    = { [0] = true, [1] = true }
-- The shooter (p2, MAST): fire_north_max_sight brain on (115,132), facing
-- north, sight 14: its shells burst on (115,125). It gets SHOOT_SHELLS
-- shells once, FIRE_DELAY engine ticks after p1 first comes within FIRE_NEAR
-- squares of its hold point HOLD_SQ (g29: p1 waited there from brain 17250 to 17279).
local SHOOTER     = 2
local HOLD_SQ     = { 115, 124 }
local FIRE_DELAY  = 0
local FIRE_NEAR   = 2   -- squares (Chebyshev) from HOLD_SQ that start the FIRE_DELAY clock
local SHOOT_SHELLS = 3

-- g29 engine 33900. Index = g29 pill #. o = owner seat, 255 = neutral.
-- c = the seat carrying it.
local PILLS = {
  [0] = { x = 136, y = 123, o = 0, a = 15 },
  [1] = { x = 126, y = 139, o = 3, a = 15 },
  [2] = { x = 138, y = 116, o = 0, a = 15 },
  [3] = { x = 135, y = 135, o = 2, a = 0 },
  [4] = { x = 145, y = 122, o = 2, a = 15 },
  [5] = { x = 139, y = 126, o = 2, a = 15 },
  [6] = { x = 107, y = 123, o = 3, a = 15 },
  [7] = { x = 113, y = 127, o = 3, a = 14 },
  [8] = { x = 123, y = 130, o = 255, a = 13 },
  [9] = { x = 122, y = 130, o = 255, a = 13 },
  [10] = { x = 117, y = 120, o = 1, a = 0, c = 1 },
  [11] = { x = 116, y = 124, o = 1, a = 15 },
  [12] = { x = 135, y = 119, o = 0, a = 15 },
  [13] = { x = 109, y = 117, o = 1, a = 15 },
  [14] = { x = 129, y = 130, o = 255, a = 14 },
  [15] = { x = 130, y = 130, o = 3, a = 0, c = 3 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 1, 90, 90, 90 },
  [1] = { 3, 90, 90, 90 },
  [2] = { 2, 90, 90, 90 },
  [3] = { 2, 85, 85, 90 },
  [4] = { 2, 90, 90, 90 },
  [5] = { 0, 90, 90, 90 },
  [6] = { 0, 71, 72, 90 },
  [7] = { 1, 86, 77, 90 },
  [8] = { 3, 65, 83, 90 },
  [9] = { 3, 75, 54, 90 },
  [10] = { 1, 88, 59, 90 },
  [11] = { 2, 90, 86, 90 },
  [12] = { 2, 90, 83, 90 },
  [13] = { 0, 90, 65, 89 },
  [14] = { 0, 77, 90, 90 },
  [15] = { 1, 86, 90, 90 },
}
local TANKS = {
  [0] = { x = 137, y = 133, dir = 195, team = 1 },
  [1] = { x = 118, y = 120, dir = 160, team = 1 },
  [2] = { x = 115, y = 132, dir = 0, team = 2 },
  [3] = { x = 130, y = 130, dir = 192, team = 2 },
}
local P1 = { armour = 40, shells = 27, mines = 37, trees = 11 }

local frame, phase, spawned = 0, "setup", {}
local A = { start = nil, pos = nil, hits = 0, dmg = 0, died = nil, sh = nil, shots = 0,
            chain_hits = 0, bare = 0, first_bare = nil, bare_at = {}, bare_dbl = nil, arm = {}, built = {} }

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

function on_choose_start(g, p) return (p % 4) + 1 end

function can_die(g, kind, n, killer, cause, pill)
  if phase ~= "run" then
    if kind == "tank" or kind == "builder" then return false end
    return nil
  end
  if kind == "tank" and n ~= 1 then return false end
  return nil
end

function can_build(g, p, action, x, y, n)
  if p == 1 and phase == "run" then return nil end
  return false
end

-- on_tank_hit is not in the compat prelude's hook list, so it takes the
-- host's own arguments (no `game` first) and uses the global `game`.
function on_tank_hit(victim, attacker, cause, amount, pill, scripted)
  local g = game
  if victim ~= 1 or phase ~= "run" then return end
  local t = g.tank(1)
  A.hits = A.hits + 1
  A.dmg = A.dmg + (amount or 0)
  g.log(string.format("%s_HIT t=%d (+%s) pill=%s amount=%s armour=%s at=(%s,%s)", TAG, g.tick(),
    rel(g.tick()), tostring(pill and (pill - 1)), tostring(amount), tostring(t and t.armour),
    tostring(t and t.mx), tostring(t and t.my)))
end

function on_tank_killed(g, p, killer, cause, scripted)
  if phase ~= "run" or p ~= 1 or A.died then return end
  A.died = g.tick()
  g.log(string.format("%s_TANK_DIED t=%d (+%s) cause=%s", TAG, g.tick(), rel(g.tick()), tostring(cause)))
end

function on_pill_placed(g, n, p, armour, scripted)
  if phase ~= "run" then return end
  local pl = g.pill(n)
  g.log(string.format("%s_PLACED t=%d (+%s) pill #%d by p%s armour=%s at=(%s,%s)", TAG, g.tick(),
    rel(g.tick()), n - 1, tostring(p), tostring(armour), tostring(pl and pl.x), tostring(pl and pl.y)))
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

-- A live pill on a square (its g29 number), or nil.
local function pill_on(g, x, y)
  for i = 0, 15 do
    local p = g.pill(i + 1)
    if p and not p.in_tank and p.x == x and p.y == y and (p.armour or 0) > 0 then return i, p end
  end
  return nil
end

-- What blocks pill i's line to p1's tank: "wall(x,y)", "pill#n(x,y)", or
-- nil (bare). Steps of 32 world units from the pill's centre to the tank.
local function blocker(g, i, p, tx, ty)
  local sx, sy = p.x * 256 + 128, p.y * 256 + 128
  local dx, dy = tx - sx, ty - sy
  local d = math.sqrt(dx * dx + dy * dy)
  local n = math.floor(d / 32)
  local tmx, tmy = math.floor(tx / 256), math.floor(ty / 256)
  local seen = {}
  for k = 1, n do
    local x = math.floor((sx + dx * k / n) / 256)
    local y = math.floor((sy + dy * k / n) / 256)
    local key = y * 256 + x
    if not seen[key] and not (x == p.x and y == p.y) and not (x == tmx and y == tmy) then
      seen[key] = true
      if (g.wall_shots(x, y) or 0) > 0 then return string.format("wall(%d,%d)", x, y) end
      local j = pill_on(g, x, y)
      if j then return string.format("pill#%d(%d,%d)", j, x, y) end
    end
  end
  return nil
end

-- At a hit on a chain pill: each live pill not ours in range of p1.
local function check_lines(g, tick, rt, hit)
  local t = g.tank(1)
  if not t or t.dead then return end
  local bare, parts = {}, {}
  for i = 0, 15 do
    local p = g.pill(i + 1)
    if p and not p.in_tank and (p.armour or 0) > 0 and not OURS[p.owner] then
      local dx, dy = t.wx - (p.x * 256 + 128), t.wy - (p.y * 256 + 128)
      if dx * dx + dy * dy <= RANGE * RANGE then
        local b = blocker(g, i, p, t.wx, t.wy)
        parts[#parts + 1] = string.format("#%d:%s", i, b or "BARE")
        if not b then bare[#bare + 1] = "#" .. i end
      end
    end
  end
  g.log(string.format("%s_CHAIN_HIT t=%d (+%d) pill #%d tank=(%d,%d) lines %s%s", TAG, tick, rt, hit,
    t.mx, t.my, table.concat(parts, " "), #bare > 0 and (" BARE_SHOT " .. table.concat(bare, ",")) or ""))
  if #bare > 0 then
    A.bare = A.bare + 1
    A.first_bare = A.first_bare or tick
    A.bare_at[hit] = tick
    for _, o in ipairs(CHAIN) do
      if o ~= hit and A.bare_at[o] and tick - A.bare_at[o] <= DBL_WINDOW and not A.bare_dbl then
        A.bare_dbl = tick
        g.log(string.format("%s_BARE_DOUBLE t=%d (+%d) #%d and #%d", TAG, tick, rt, o, hit))
      end
    end
  end
end

function on_tick(g, tick)
  frame = frame + 1
  for _, p in ipairs({ 0, 2, 3 }) do
    if not spawned[p] and frame >= 2 * (p + 1) then
      spawned[p] = true
      if p == SHOOTER then
        g.spawn_bot{ slot = p, name = "MAST shooter p2", brain = "fire_north_max_sight", team = TANKS[p].team,
                     start = (p % 4) + 1 }
      else
        g.spawn_bot{ slot = p, name = "held p" .. p, brain = "idle", team = TANKS[p].team, start = (p % 4) + 1 }
      end
    end
  end
  -- the teams as in g29 (HELM p0-1, MAST p2-3): the spawn's team alone
  -- does not ally the seats, so set it (alarm_far's pattern)
  if frame <= 400 then
    for p = 0, 3 do if spawned[p] then g.set_team(p, TANKS[p].team) end end
  end
  for _, p in ipairs({ 0, 2, 3 }) do if not g.tank(p) then return end end
  if phase == "setup" then
    if frame >= 20 then for _, p in ipairs({ 0, 2, 3 }) do hold(g, p) end end
    if frame == 30 then set_world(g) end
    if frame == 40 then
      spawned[1] = true
      local u, err = g.spawn_bot{ slot = 1, name = "HELM p1", team = 1, start = 2,
                                  init = g.init_tokens(TOKENS) }
      if u == nil then g.log(TAG .. " spawn_bot(p1) failed: " .. tostring(err)) end
      phase = "wait_p1"
    end
    return
  end
  local m1 = g.tank(1)
  if phase == "wait_p1" then
    for _, p in ipairs({ 0, 2, 3 }) do hold(g, p) end
    if not m1 then return end
    set_world(g)
    local s = TANKS[1]
    g.teleport(1, s.x, s.y, s.dir); g.set_speed(1, 0)
    g.set_stocks(1, P1)
    g.set_stocks(SHOOTER, { shells = 0 })
    A.start = g.tick()
    A.sh = P1.shells
    for _, i in ipairs(CHAIN) do A.arm[i] = PILLS[i].a end
    g.log(string.format("%s_START t=%d p1=(%d,%d) arm=%d sh=%d tr=%d allied01=%s allied13=%s tokens=%s", TAG,
      A.start, s.x, s.y, P1.armour, P1.shells, P1.trees, tostring(g.allied(0, 1)), tostring(g.allied(1, 3)),
      TOKENS))
    for i = 0, 15 do
      local q = g.pill(i + 1)
      g.log(string.format("%s_PILL0 #%d %s", TAG, i, q and string.format("(%s,%s) owner=%s armour=%s in_tank=%s",
        tostring(q.x), tostring(q.y), tostring(q.owner), tostring(q.armour), tostring(q.in_tank)) or "nil"))
    end
    phase = (WARM > 0) and "warm" or "run"
    A.warm_end = A.start + WARM
    return
  end
  if phase == "warm" then
    for _, p in ipairs({ 0, 2, 3 }) do hold(g, p) end
    if m1 and not m1.dead then hold(g, 1) end
    if tick >= A.warm_end then
      local w = g.tank(1)
      g.set_stocks(1, P1)
      A.start = g.tick(); A.sh = P1.shells
      for _, i in ipairs(CHAIN) do local q = g.pill(i + 1); A.arm[i] = q and (q.in_tank and -1 or q.armour) or -2 end
      g.log(string.format("%s_WARM_END t=%d p1=(%s,%s) dead=%s", TAG, A.start, tostring(w and w.mx),
        tostring(w and w.my), tostring(w and w.dead)))
      phase = "run"
    end
    return
  end
  if phase ~= "run" then return end
  for _, p in ipairs({ 0, 2, 3 }) do hold(g, p) end
  local rt = tick - A.start
  -- the shooter: shells once, FIRE_DELAY after p1 first stands on HOLD_SQ
  if m1 and not m1.dead and not A.hold_at
     and math.max(math.abs(m1.mx - HOLD_SQ[1]), math.abs(m1.my - HOLD_SQ[2])) <= FIRE_NEAR then
    A.hold_at = tick
    g.log(string.format("%s_NEAR_HOLD t=%d (+%d) p1 at (%d,%d), %d or fewer squares from (%d,%d)",
      TAG, tick, rt, m1.mx, m1.my, FIRE_NEAR, HOLD_SQ[1], HOLD_SQ[2]))
  end
  if m1 and not m1.dead and not A.on_hold and m1.mx == HOLD_SQ[1] and m1.my == HOLD_SQ[2] then
    A.on_hold = tick
    g.log(string.format("%s_ON_HOLD t=%d (+%d) p1 on (%d,%d)", TAG, tick, rt, HOLD_SQ[1], HOLD_SQ[2]))
  end
  if A.hold_at and not A.fire_given and tick >= A.hold_at + FIRE_DELAY then
    A.fire_given = tick
    g.set_stocks(SHOOTER, { shells = SHOOT_SHELLS })
    g.log(string.format("%s_SHOOTER_ARMED t=%d (+%d) p2 shells=%d", TAG, tick, rt, SHOOT_SHELLS))
  end
  local m2 = g.tank(SHOOTER)
  if m2 and A.fire_given then
    if A.sh2 and m2.shells < A.sh2 then
      g.log(string.format("%s_SHOOTER_SHOT t=%d (+%d) from=(%d,%d) dir=%s", TAG, tick, rt, m2.mx, m2.my, tostring(m2.dir)))
    end
    A.sh2 = m2.shells
  end
  if A.fire_given and tick - A.fire_given <= 200 and tick % 4 == 0 then
    for _, sh in ipairs(g.shells() or {}) do
      if sh.wx and math.floor(sh.wx / 256) == HOLD_SQ[1] then
        g.log(string.format("%s_SHELL t=%d (+%d) at=(%d,%d)", TAG, tick, rt, math.floor(sh.wx / 256), math.floor(sh.wy / 256)))
      end
    end
  end
  if m1 and not A.died and not m1.dead then
    local key = m1.mx * 256 + m1.my
    if key ~= A.pos then
      A.pos = key
      g.log(string.format("%s_POS +%d (%d,%d) arm=%d sh=%d tr=%d pills=%d", TAG, rt, m1.mx, m1.my, m1.armour,
        m1.shells, m1.trees, m1.pills or -1))
    end
    if m1.shells < (A.sh or m1.shells) then
      A.shots = A.shots + 1
      g.log(string.format("%s_P1_SHOT t=%d (+%d) at=(%d,%d) dir=%s", TAG, tick, rt, m1.mx, m1.my, tostring(m1.dir)))
    end
    A.sh = m1.shells
  end
  for _, i in ipairs(CHAIN) do
    local p = g.pill(i + 1)
    local a = p and (p.in_tank and -1 or p.armour) or -2
    if a >= 0 and A.arm[i] and A.arm[i] >= 0 and a < A.arm[i] then
      A.chain_hits = A.chain_hits + 1
      check_lines(g, tick, rt, i)
    elseif a ~= A.arm[i] then
      g.log(string.format("%s_PILL t=%d (+%d) #%d armour=%d", TAG, tick, rt, i, a))
    end
    A.arm[i] = a
  end
  local done = rt >= RUN_END or (A.died and tick - A.died >= 100)
               or (A.bare_dbl and tick - A.bare_dbl >= BARE_TAIL)
  if done then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("shots=%d chain_hits=%d bare_shots=%d first_bare=%s bare_double=%s died=%s hits=%d dmg=%d arm8=%s arm9=%s",
    A.shots, A.chain_hits, A.bare, rel(A.first_bare), rel(A.bare_dbl), rel(A.died), A.hits, A.dmg, tostring(A.arm[8]),
    tostring(A.arm[9]))
  g.log(string.format("%s_END t=%d (+%s)", TAG, g.tick(), rel(g.tick())))
  g.log(TAG .. "_RESULT " .. s)
  if A.bare_dbl then return false, "p1 made a double take with a pill left bare (no blocker); " .. s end
  if A.died then return false, "p1 died; " .. s end
  return true, s
end
