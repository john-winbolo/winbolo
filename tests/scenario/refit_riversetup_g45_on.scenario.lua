-- refit_riversetup_g45_on -- HELM defaults (SETUP_NO_WATER): a tank with no boat never drives into the river to reach a river setup point; the setup moves to land or the builder roads the leg first.
-- REFIT pair refit_riversetup_g45_off / refit_riversetup_g45_on (2026-12-16).
--
-- Andrew, Dec 16 2026, on hvm19 g45 p0 near brain 86300: "Fix this with a
-- refit of this from this moment in the game also". The bug: C.SETUP_NO_WATER
-- (fcede69d6) checks the take's setup leg, but its road / reject logic runs
-- only when the tank is parked AT the setup point. A tank with no boat that
-- stalls in the river short of the setup point never gets there.
--
-- THE CASE, g45 p0 from brain 86300 (engine 172600). p0 (HELM) picks
-- attack_pill on enemy pill #11 (140,137). PT2 reuses its standing cover
-- (PT2_REUSE_BLOCKERS) and picks the standoff (133.17,138.53), bearing 262.
-- The setup point is (130.94,138.84), on the river square (130,138). The leg
-- squares are (130,138) river, (131,138) river, (132,138) grass, (133,138)
-- forest: 2 river squares, so the leg passes with penalty 150. The tank has
-- no boat. It drives into the river at (131,138), slows to a stop short of
-- the setup point, STUCK_RECOVERY fires, escape_water takes over and the
-- take ends. #11 lives. No SETUP_WATER line prints.
--
-- THE MAP, maps/refit_riversetup_g45_on.map (the pair's maps are the same file), is g45's
-- whole field at engine 172600 (brain 86300) from the series' brainrec.btr
-- (debug series 20261216_142043_1_hvm19g45bcb_HELMp01_L, part 17, seed
-- 12149145, HELM p0-1 vs MAST p2-3).
--
-- THE STATE (engine 172600): every pill's square, owner and armour; every
-- base's owner and stock. Pill #1 is in p1's tank, #13 in p3's. No pill
-- anger is set: every pill fires at the engine's own calm rate. p0 (HELM
-- GoalHunter, fresh brain) starts on its brain-86384 square (132,142) dir
-- 217, armour 40, shells 29, mines 0, trees 4 (its stocks at brain 86384),
-- no pill.
--
-- THE OTHER TANKS p1 (ours, (116,141)), p2 (113,125) and p3 (143,126), on
-- their g45 squares, run the idle brain, never fire, are put back on their
-- square every tick and cannot die. Their builders are refused every order.
--
-- THE STAGING (each one is needed and named here):
--   * TEST_FORCE_GOAL=attack_pill:140:137 on both runs. With the learned goal
--     weights (the default) p0 picks another pill first; the pair tests the
--     drive to the setup point, not the goal choice.
--   * p0 starts at its brain-86384 square and stocks (above), builder in
--     the tank.
--   * cfg PILL_REPOSITION_ENABLED=false on both runs. A fresh brain picks
--     a capture_pill reposition of our pill #2 that the g45 brain had
--     already turned down (no_back_surplus); this keeps p0 on the #11 take.
--   * p1 runs the idle brain and is held at (116,141), its g45 square.
--   * off only: cfg SETUP_NO_WATER=false (the knob under test).
--
-- PASS (the script verdict), within RUN_END engine ticks of the start:
--   off (WANT bug): p0 drives into a river square with no boat and #11
--     still stands at RUN_END.
--   on (WANT fix): p0 kills #11 and does not die.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=8000 bots=0 ai=yesfull gametype=open seed=12149145
-- GATE: print2=PP_TO_APPROACH

local TOKENS = "cfg=PILL_REPOSITION_ENABLED=false;cfg=TEST_FORCE_GOAL=attack_pill:140:137"
local WANT   = "fix"          -- "bug" or "fix"
local TAG    = "RSETUP"

local RUN_END   = 7000      -- engine ticks after the start
local GOAL_PILL = 11             -- g45 pill #11 (140,137), enemy, armour 15

-- g45 engine 172600. Index = g45 pill #. o = owner seat, 255 = neutral.
-- c = the seat carrying it.
local PILLS = {
  [0] = { x = 143, y = 135, o = 3, a = 15 },
  [1] = { x = 98, y = 126, o = 1, a = 0, c = 1 },
  [2] = { x = 142, y = 142, o = 1, a = 15 },
  [3] = { x = 141, y = 135, o = 1, a = 15 },
  [4] = { x = 133, y = 119, o = 3, a = 15 },
  [5] = { x = 124, y = 127, o = 2, a = 15 },
  [6] = { x = 107, y = 118, o = 0, a = 7 },
  [7] = { x = 137, y = 137, o = 0, a = 14 },
  [8] = { x = 115, y = 123, o = 2, a = 15 },
  [9] = { x = 147, y = 143, o = 1, a = 15 },
  [10] = { x = 148, y = 134, o = 2, a = 15 },
  [11] = { x = 140, y = 137, o = 3, a = 15 },
  [12] = { x = 153, y = 143, o = 3, a = 15 },
  [13] = { x = 111, y = 125, o = 3, a = 0, c = 3 },
  [14] = { x = 108, y = 117, o = 2, a = 12 },
  [15] = { x = 105, y = 117, o = 2, a = 15 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 0, 90, 90, 90 },
  [1] = { 3, 90, 83, 90 },
  [2] = { 3, 79, 73, 90 },
  [3] = { 3, 90, 90, 90 },
  [4] = { 2, 90, 90, 90 },
  [5] = { 3, 8, 8, 8 },
  [6] = { 3, 90, 80, 90 },
  [7] = { 1, 90, 85, 90 },
  [8] = { 1, 90, 31, 90 },
  [9] = { 3, 90, 90, 90 },
  [10] = { 3, 77, 87, 90 },
  [11] = { 0, 55, 20, 74 },
  [12] = { 0, 69, 20, 90 },
  [13] = { 0, 68, 24, 59 },
  [14] = { 3, 31, 4, 90 },
  [15] = { 0, 85, 8, 90 },
}
local TANKS = {
  [0] = { x = 132, y = 142, dir = 217, team = 1 },
  [1] = { x = 116, y = 141, dir = 228, team = 1 },
  [2] = { x = 113, y = 125, dir = 227, team = 2 },
  [3] = { x = 143, y = 126, dir = 73, team = 2 },
}
local P0 = { armour = 40, shells = 29, mines = 0, trees = 4 }

-- Engine terrain codes (global.h): BUILDING 0 (wall), HALFBUILDING 8.
local WALL = { [0] = "wall", [8] = "halfwall" }
local RIVER = 1   -- engine terrain code RIVER

local frame, phase, spawned = 0, "setup", {}
local A = { start = nil, pos = nil, hits = 0, dmg = 0, died = nil, kill = nil, pick = nil, parm = nil,
            bkey = nil, walled = nil, walled_sq = nil, wall_ticks = 0, outs = 0,
            river = nil, river_ticks = 0, rkey = nil, rrun = 0, rstall = 0, rstall_sq = nil }

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

function on_choose_start(g, p) return (p % 4) + 1 end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" and n ~= 0 then return false end
  if kind == "tank" and n == 0 and phase ~= "run" then return false end
  return nil
end

-- The held tanks' builders get no order; p0's builder works as in a game.
function can_build(g, p, action, x, y, n)
  if p ~= 0 then return false end
  return nil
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

-- p0's builder: log each state / square change, and count the engine ticks
-- he stands out of the tank on a wall or half-wall square.
local function track_builder(g, tick, rt)
  local b = g.builder(0)
  if not b then return end
  local tt = (b.state ~= "in_tank") and g.map_tile(b.mx, b.my) or nil
  local key = string.format("%s|%d|%d|%s", b.state, b.mx or 0, b.my or 0, tostring(b.job))
  if key ~= A.bkey then
    if b.state == "going" and not (A.bkey or ""):find("^going") then A.outs = A.outs + 1 end
    A.bkey = key
    g.log(string.format("%s_BUILDER t=%d (+%d) state=%s at=(%d,%d) tt=%s job=%s trees=%d", TAG, tick, rt,
      b.state, b.mx or 0, b.my or 0, tostring(tt), tostring(b.job), b.trees or 0))
  end
  if tt and WALL[tt] then
    A.wall_ticks = A.wall_ticks + 1
    if not A.walled then
      A.walled, A.walled_sq = tick, string.format("(%d,%d) %s", b.mx, b.my, WALL[tt])
      g.log(string.format("%s_BUILDER_ON_WALL t=%d (+%d) at=%s", TAG, tick, rt, A.walled_sq))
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
      g.log(string.format("%s_POS +%d (%d,%d) arm=%d sh=%d tr=%d", TAG, rt, m0.mx, m0.my,
        m0.armour, m0.shells, m0.trees))
    end
  end
  -- p0 on a river square with no boat: count the engine ticks, and the
  -- longest run with no square change (a stall).
  if not A.died and not m0.dead and not m0.boat and g.map_tile(m0.mx, m0.my) == RIVER then
    A.river_ticks = A.river_ticks + 1
    local k = m0.mx * 256 + m0.my
    if k ~= A.rkey then A.rkey, A.rrun = k, 0 end
    A.rrun = A.rrun + 1
    if A.rrun > A.rstall then
      A.rstall = A.rrun
      A.rstall_sq = string.format("(%d,%d)", m0.mx, m0.my)
    end
    if not A.river then
      A.river = tick
      g.log(string.format("%s_RIVER t=%d (+%d) p0 in river, no boat, at=(%d,%d)", TAG, tick, rt, m0.mx, m0.my))
    end
  else
    A.rkey, A.rrun = nil, 0
  end
  track_builder(g, tick, rt)
  local gp = g.pill(GOAL_PILL + 1)
  local parm = gp and (gp.in_tank and -1 or gp.armour) or -2
  if parm ~= A.parm then
    A.parm = parm
    g.log(string.format("%s_PILL11 t=%d (+%d) armour=%d", TAG, tick, rt, parm))
    if parm == 0 and not A.kill then A.kill = tick end
  end
  local done = rt >= RUN_END or (A.pick and tick - A.pick >= 100)
               or (A.kill and not A.pick and tick - A.kill >= 600) or (A.died and tick - A.died >= 100)
  if done then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("kill=%s pick=%s died=%s hits=%d dmg=%d river=%s river_ticks=%d stall=%d%s outs=%d",
    rel(A.kill), rel(A.pick), rel(A.died), A.hits, A.dmg, rel(A.river), A.river_ticks,
    A.rstall, A.rstall_sq and (" at " .. A.rstall_sq) or "", A.outs)
  g.log(string.format("%s_END t=%d (+%s)", TAG, g.tick(), rel(g.tick())))
  g.log(TAG .. "_RESULT " .. s)
  if WANT == "bug" then
    return A.river ~= nil and A.kill == nil, (A.river and "p0 in river, #11 lives (the bug shows): " or "p0 never in river: ") .. s
  end
  return A.kill ~= nil and A.died == nil, s
end
