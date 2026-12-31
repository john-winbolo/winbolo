-- refit_watersetup_g45_on -- HELM defaults (SETUP_NO_WATER): the builder roads the river on the setup -> standoff leg first.
-- REFIT pair refit_watersetup_g45_off / refit_watersetup_g45_on (2026-12-16).
--
-- Andrew, Dec 16 2026, on hvm19 g45 p0: "it's not ideal a standoff is in
-- water ... we should avoid this situation somehow. ideally have it build
-- roads on all tiles from setup to standoff beforehand? otherwise just
-- reject it".
--
-- THE CASE, g45 p0 from brain 23101 (engine 46202). p0 (HELM) takes neutral
-- pill #14 (125,138). The plan put the standoff point on land at
-- (124.7,145.7) but the setup point (approach) at (124.5,147.9): square
-- (124,147) is river. p0 drove west along the river in a boat and parked at
-- the setup point in the boat (brain 23408 to 24285). It then planned again:
-- standoff (122,131), setup (122.2,129.4), river again. p0 drove north past
-- pill #14 (10 damage), got stuck in the water at (122,129) (brain 24665 to
-- 24856) and lost shells, then fled the water (escape_water). The standoff
-- water rule (STANDOFF_NO_WATER) checks the standoff spot only, never the
-- setup point or the setup -> standoff leg.
--
-- THE SAME PLAY 30 S EARLIER. Before that game play, from brain 20150, p0
-- already went for #14 once and drove to the same water setup ((122,131)
-- standoff, escape_water at brain 21053). This arena starts there: from
-- that state a solo p0 plans pill #14 exactly as at brain 23106, standoff
-- (124.5,145.8), setup (124.2,148.1) on river, every run.
--
-- THE MAP, maps/refit_watersetup_g45_on.map (the pair's maps are the same file), is g45's
-- whole field at engine 40300 (brain 20150) from the series' brainrec.btr
-- (debug series 20261216_142043_1_hvm19g45bcb_HELMp01_L, part 4, Bobs
-- Country Bunker, seed 12149145, HELM p0-1 vs MAST p2-3).
--
-- THE STATE (engine 40300): every pill's square, owner and armour; every
-- base's owner and stock. Pill #3 is in p1's tank, #9 in p3's, #12 in
-- p2's. No pill anger is set: every pill fires at the engine's own calm
-- rate. p0 (HELM GoalHunter, fresh brain) starts on its g45 square
-- (137,138) dir 152, armour 40, mines 0, trees 20, no pill, builder in the
-- tank.
--
-- THE OTHER TANKS p1 (ours, (140,141)), p2 (110,136) and p3 (107,122), on
-- their g45 squares, run the idle brain, never fire, are put back on their
-- square every tick and cannot die. Their builders are refused every order.
--
-- THE STAGING (each one is needed and named here):
--   * cfg TEST_FORCE_GOAL=attack_pill:125:138 pins p0's goal on pill #14.
--     It also turns off refuel, flee, stuck escape and attack abort.
--   * p0 has 28 shells, its count at the brain 23101 plan. At brain 20150
--     it had 4, and a 4-shell tank asks for a blitz commander instead.
--   * p1 runs the idle brain, so p0 takes the pill alone (no blitz wait).
--   * off only: cfg SETUP_NO_WATER=false (the knob under test).
--
-- PASS (the script verdict), within RUN_END engine ticks of the start:
--   off (WANT bug): p0 parks on a water square (river, boat or deep sea,
--     or in a boat) for PARK_TICKS (300) engine ticks and #14 still stands
--     at RUN_END.
--   on (WANT fix): p0 kills #14, does not die, and spends at most
--     WATER_MAX (1100) engine ticks on water: the 300-tick park plus the
--     approved road wait SETUP_ROAD_WAIT (800 engine ticks).
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=9000 bots=0 ai=yesfull gametype=open seed=12149145
-- GATE: print2=PP_TO_APPROACH

local TOKENS = "cfg=TEST_FORCE_GOAL=attack_pill:125:138"
local WANT   = "fix"          -- "bug" or "fix"
local TAG    = "WSETUP"

local RUN_END   = 8000      -- engine ticks after the start
local GOAL_PILL = 14             -- g45 pill #14 (125,138), neutral, armour 15
local PARK_TICKS = 300           -- engine ticks on one water square = parked in water
local WATER_MAX = 1100           -- fix: engine ticks on water at most (park 300 + road wait 800)

-- g45 engine 40300. Index = g45 pill #. o = owner seat, 255 = neutral.
-- c = the seat carrying it.
local PILLS = {
  [0] = { x = 138, y = 133, o = 1, a = 15 },
  [1] = { x = 126, y = 146, o = 0, a = 15 },
  [2] = { x = 125, y = 142, o = 0, a = 15 },
  [3] = { x = 131, y = 130, o = 1, a = 0, c = 1 },
  [4] = { x = 133, y = 124, o = 1, a = 14 },
  [5] = { x = 138, y = 118, o = 255, a = 15 },
  [6] = { x = 125, y = 141, o = 0, a = 15 },
  [7] = { x = 145, y = 144, o = 1, a = 15 },
  [8] = { x = 130, y = 130, o = 3, a = 15 },
  [9] = { x = 118, y = 124, o = 3, a = 0, c = 3 },
  [10] = { x = 129, y = 122, o = 2, a = 15 },
  [11] = { x = 137, y = 106, o = 255, a = 15 },
  [12] = { x = 107, y = 141, o = 2, a = 0, c = 2 },
  [13] = { x = 107, y = 139, o = 2, a = 15 },
  [14] = { x = 125, y = 138, o = 255, a = 15 },
  [15] = { x = 101, y = 136, o = 2, a = 15 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 0, 68, 32, 90 },
  [1] = { 0, 90, 90, 90 },
  [2] = { 0, 90, 90, 90 },
  [3] = { 0, 90, 90, 90 },
  [4] = { 0, 90, 69, 90 },
  [5] = { 3, 90, 90, 90 },
  [6] = { 3, 90, 90, 90 },
  [7] = { 1, 90, 90, 90 },
  [8] = { 1, 90, 90, 90 },
  [9] = { 3, 90, 90, 90 },
  [10] = { 3, 84, 89, 90 },
  [11] = { 2, 90, 90, 90 },
  [12] = { 2, 71, 56, 90 },
  [13] = { 2, 90, 87, 90 },
  [14] = { 3, 46, 12, 90 },
  [15] = { 1, 90, 40, 90 },
}
local TANKS = {
  [0] = { x = 137, y = 138, dir = 152, team = 1 },
  [1] = { x = 140, y = 141, dir = 145, team = 1 },
  [2] = { x = 110, y = 136, dir = 98, team = 2 },
  [3] = { x = 107, y = 122, dir = 59, team = 2 },
}
local P0 = { armour = 40, shells = 28, mines = 0, trees = 20 }

-- Engine terrain codes (global.h): RIVER 1, BOAT 9, DEEP SEA 255.
local WATER = { [1] = "river", [9] = "boat", [255] = "deepsea" }

local frame, phase, spawned = 0, "setup", {}
local A = { start = nil, pos = nil, hits = 0, dmg = 0, died = nil, kill = nil, pick = nil, parm = nil,
            wsq = nil, wsince = nil, park = nil, park_sq = nil, wticks = 0, boat = nil }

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

-- p0 on a water square (river, boat, deep sea) or in a boat.
local function track_water(g, m0, tick, rt)
  local tt = g.map_tile(m0.mx, m0.my)
  local wet = WATER[tt] or (m0.boat and "inboat")
  if m0.boat ~= A.boat then
    A.boat = m0.boat
    g.log(string.format("%s_BOAT t=%d (+%d) boat=%s at=(%d,%d)", TAG, tick, rt, tostring(m0.boat), m0.mx, m0.my))
  end
  if not wet then A.wsq, A.wsince = nil, nil; return end
  A.wticks = A.wticks + 1
  local key = m0.mx * 256 + m0.my
  if key ~= A.wsq then A.wsq, A.wsince = key, tick; return end
  if not A.park and tick - A.wsince >= PARK_TICKS and not A.kill then
    A.park, A.park_sq = tick, string.format("(%d,%d) %s", m0.mx, m0.my, wet)
    g.log(string.format("%s_WATER_PARK t=%d (+%d) at=%s since +%d arm=%d sh=%d", TAG, tick, rt, A.park_sq,
      A.wsince - A.start, m0.armour, m0.shells))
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
    if s.boat then g.set_boat(0, true) end
    A.start = g.tick()
    g.log(string.format("%s_START t=%d p0=(%d,%d) arm=%d sh=%d want=%s", TAG, A.start, s.x, s.y,
      P0.armour, P0.shells, WANT))
    phase = "run"
    return
  end
  if phase ~= "run" then return end
  local rt = tick - A.start
  if not A.died and not m0.dead then
    local key = m0.mx * 256 + m0.my
    if key ~= A.pos then
      A.pos = key
      g.log(string.format("%s_POS +%d (%d,%d) tt=%d boat=%s arm=%d sh=%d tr=%d", TAG, rt, m0.mx, m0.my,
        g.map_tile(m0.mx, m0.my) or -1, tostring(m0.boat), m0.armour, m0.shells, m0.trees))
    end
    track_water(g, m0, tick, rt)
  end
  local gp = g.pill(GOAL_PILL + 1)
  local parm = gp and (gp.in_tank and -1 or gp.armour) or -2
  if parm ~= A.parm then
    A.parm = parm
    g.log(string.format("%s_PILL14 t=%d (+%d) armour=%d", TAG, tick, rt, parm))
    if parm == 0 and not A.kill then A.kill = tick end
  end
  local done = rt >= RUN_END or (A.pick and tick - A.pick >= 100) or (A.died and tick - A.died >= 100)
  if done then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("kill=%s pick=%s died=%s hits=%d dmg=%d park=%s%s wticks=%d", rel(A.kill),
    rel(A.pick), rel(A.died), A.hits, A.dmg, rel(A.park), A.park_sq and (" " .. A.park_sq) or "", A.wticks)
  g.log(string.format("%s_END t=%d (+%s)", TAG, g.tick(), rel(g.tick())))
  g.log(TAG .. "_RESULT " .. s)
  if WANT == "bug" then
    return A.park ~= nil and A.kill == nil, (A.park and "water park (the bug shows): " or "no water park: ") .. s
  end
  return A.kill ~= nil and A.died == nil and A.wticks <= WATER_MAX, s
end
