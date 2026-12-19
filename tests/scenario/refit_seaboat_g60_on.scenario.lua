-- refit_seaboat_g60_on -- HELM defaults (CAPTURE_FREE_SEA_JOBS): the free capture's own boat build goes out.
-- REFIT pair refit_seaboat_g60_off / refit_seaboat_g60_on (2026-12-19).
--
-- THE BUG (absence seizure): hvm20 r01_g60_bcb p0 (HELM) stood still at
-- (131,148) from game minute 4.61 for 5.0 min and again from 11.17 for
-- 8.5 min, goal capture_pill #2, substate build_boat, builder in the tank.
-- Same pattern in hvm21 r01_g58_bcb p0 (97,137) and hvm19 r01_g03_chew p0
-- (108,110). Pill #2 lies dead in deep sea at (131,151). The sea plan parks
-- the tank on the boarding square F (131,148) next to the river square S
-- (131,149) and asks the builder for a boat on S. The capture's free check
-- (CAPTURE_FREE_PILL_WSIM) passes ("free ... arrived=true"), so
-- CAPTURE_FREE_NO_BUILDER_TRIPS (capture_keep_builder.free_trip_block)
-- drops every builder send, the boat build too. No SEA_DISPATCH line ever;
-- build_boat times out every 3,000 brain ticks (1 min) and comes back.
--
-- THE MAP, maps/refit_seaboat_g60_on.map (the pair's maps are the same file), is g60's
-- whole field at engine 26000 (brain 13000) from the part's brainrec.btr
-- (debug series 20261218_055028_1, part 3 of 46, Bobs Country Bunker, seed
-- 12149160, HELM p0-1 vs MAST p2-3). The sea plan started at brain 13038.
--
-- THE STATE (engine 26000): every pill's square, owner and armour; every
-- base's owner and stock. Pill #2 (seat 2's) is dead (armour 0) in deep sea
-- at (131,151). No pill anger is set. p0 (HELM GoalHunter, fresh brain)
-- starts on its g60 square (139,147) with its stocks: armour 40, shells 8,
-- mines 0, trees 12, builder in the tank.
--
-- THE OTHER TANKS p1 (ours), p2 and p3 stand on their squares during the
-- stall (engine 27558). They run the idle brain, never fire, are put back
-- on their square every tick and cannot die. Their builders are refused
-- every order.
--
-- THE STAGING (each one is needed and named here):
--   * deep sea back under pill #2 (on_setup; the map loader puts road there).
--   * no forced goal: p0 picks the capture of pill #2 itself, as in g60 (a
--     TEST_FORCE_GOAL capture has no sea plan, so it cannot show the bug).
--   * off only: cfg CAPTURE_FREE_SEA_JOBS=false (the knob under test).
--
-- PASS (the script verdict), within RUN_END engine ticks of the start:
--   off (WANT bug): p0 stands on one square for STILL_TICKS (6000 engine
--     ticks = 1 min) and no boat is built.
--   on (WANT fix): the boat is built (S turns to boat or p0 is in a boat)
--     and p0 never stands on one square for STILL_TICKS.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=17000 bots=0 ai=yesfull gametype=open seed=12149160
-- GATE: print2=SEA_DISPATCH

local TOKENS = "cfg=CAPTURE_FREE_SEA_JOBS=true"
local WANT   = "fix"          -- "bug" or "fix"
local TAG    = "SEABOAT"

local RUN_END     = 15000       -- engine ticks after the start (2.5 min)
local GOAL_PILL   = 2           -- g60 pill #2 (131,151), dead in deep sea
local STILL_TICKS = 6000        -- engine ticks on one square = absence seizure (1 min)
local S_SQ        = { 131, 149 } -- the plan's river square S (boat site)
local T_BOAT      = 9           -- engine terrain code BOAT (global.h)

-- g60 engine 26000. Index = g60 pill #. o = owner seat, 255 = neutral.
-- c = the seat carrying it.
local PILLS = {
  [0] = { x = 134, y = 142, o = 0, a = 15 },
  [1] = { x = 117, y = 135, o = 255, a = 15 },
  [2] = { x = 131, y = 151, o = 2, a = 0 },
  [3] = { x = 131, y = 130, o = 255, a = 3 },
  [4] = { x = 147, y = 119, o = 255, a = 15 },
  [5] = { x = 138, y = 118, o = 255, a = 3 },
  [6] = { x = 135, y = 141, o = 0, a = 15 },
  [7] = { x = 141, y = 141, o = 1, a = 15 },
  [8] = { x = 107, y = 106, o = 255, a = 15 },
  [9] = { x = 118, y = 124, o = 255, a = 15 },
  [10] = { x = 125, y = 106, o = 255, a = 15 },
  [11] = { x = 137, y = 106, o = 255, a = 15 },
  [12] = { x = 107, y = 141, o = 255, a = 15 },
  [13] = { x = 105, y = 119, o = 255, a = 15 },
  [14] = { x = 125, y = 138, o = 255, a = 15 },
  [15] = { x = 101, y = 132, o = 255, a = 15 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 0, 43, 52, 90 },
  [1] = { 0, 90, 90, 90 },
  [2] = { 0, 90, 80, 90 },
  [3] = { 0, 73, 74, 90 },
  [4] = { 0, 88, 68, 90 },
  [5] = { 3, 30, 66, 90 },
  [6] = { 3, 90, 90, 90 },
  [7] = { 3, 90, 90, 90 },
  [8] = { 3, 90, 90, 90 },
  [9] = { 255, 90, 90, 90 },
  [10] = { 255, 90, 90, 90 },
  [11] = { 2, 90, 90, 90 },
  [12] = { 2, 90, 90, 90 },
  [13] = { 2, 90, 90, 90 },
  [14] = { 0, 90, 81, 90 },
  [15] = { 3, 90, 66, 90 },
}
local TANKS = {
  [0] = { x = 139, y = 147, dir = 62, team = 1 },
  [1] = { x = 136, y = 119, dir = 135, team = 1 },
  [2] = { x = 128, y = 119, dir = 119, team = 2 },
  [3] = { x = 125, y = 139, dir = 82, team = 2 },
}
local P0 = { armour = 40, shells = 8, mines = 0, trees = 12 }

-- The map loader puts ROAD under a map pill on deep sea (bolo_map.c). Pill
-- #2 lay on real deep sea in g60: put the deep sea back before the start
-- (tests/scenario/water_pills.scenario.lua does the same).
local T_DEEP_SEA = 0xFF
local SEA_PILLS  = { { 131, 151 } }

function on_setup(g)
  for _, p in ipairs(SEA_PILLS) do g.set_tile(p[1], p[2], T_DEEP_SEA) end
end

local frame, phase, spawned = 0, "setup", {}
local A = { start = nil, pos = nil, since = nil, still_max = 0, seize = nil, seize_sq = nil,
            died = nil, pick = nil, boat = nil, boat_t = nil, s_boat = nil }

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
    A.since = A.start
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
      A.pos, A.since = key, tick
      g.log(string.format("%s_POS +%d (%d,%d) tt=%d boat=%s arm=%d sh=%d tr=%d", TAG, rt, m0.mx, m0.my,
        g.map_tile(m0.mx, m0.my) or -1, tostring(m0.boat), m0.armour, m0.shells, m0.trees))
    end
    local still = tick - A.since
    if still > A.still_max then A.still_max = still end
    if not A.seize and still >= STILL_TICKS and not A.pick then
      A.seize, A.seize_sq = tick, string.format("(%d,%d)", m0.mx, m0.my)
      g.log(string.format("%s_STILL t=%d (+%d) at=%s since +%d tr=%d (absence seizure)", TAG, tick, rt,
        A.seize_sq, A.since - A.start, m0.trees))
    end
    if m0.boat and not A.boat then
      A.boat = tick
      g.log(string.format("%s_INBOAT t=%d (+%d) at=(%d,%d)", TAG, tick, rt, m0.mx, m0.my))
    end
  end
  if not A.s_boat and g.map_tile(S_SQ[1], S_SQ[2]) == T_BOAT then
    A.s_boat = tick
    g.log(string.format("%s_BOAT_BUILT t=%d (+%d) S=(%d,%d)", TAG, tick, rt, S_SQ[1], S_SQ[2]))
  end
  local done = rt >= RUN_END or (A.pick and tick - A.pick >= 100) or (A.died and tick - A.died >= 100)
  if done then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local built = A.s_boat or A.boat
  local s = string.format("boat_built=%s inboat=%s pick=%s died=%s still_max=%d seize=%s%s", rel(A.s_boat),
    rel(A.boat), rel(A.pick), rel(A.died), A.still_max, rel(A.seize), A.seize_sq and (" " .. A.seize_sq) or "")
  g.log(string.format("%s_END t=%d (+%s)", TAG, g.tick(), rel(g.tick())))
  g.log(TAG .. "_RESULT " .. s)
  if WANT == "bug" then
    return A.seize ~= nil and not built, (A.seize and "absence seizure, no boat (the bug shows): " or "no seizure: ") .. s
  end
  return built ~= nil and A.seize == nil and A.died == nil, s
end
