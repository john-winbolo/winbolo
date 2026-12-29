-- refit_tripnav_g45ffd_on -- HELM defaults (TRIP_RACE_PROJECT_NAV): the race walks the builder back to the tank moving along its NAV; a stranded walk back gets the meet plan, and the tank drives to rescue him.
-- REFIT pair refit_tripnav_g45ffd_off / refit_tripnav_g45ffd_on (2026-12-16),
-- the refit_ffdrop_g45 case (same map, state, staging and seed) at the
-- default land-race margin M=40.
--
-- Andrew, Dec 16 2026: "A pass needs the tank to project that the builder
-- would get stranded, and then actively rescue it, so the builder lives."
--
-- THE CASE, g45 p0 (HELM), as refit_ffdrop_g45_on runs it (FIREFIGHT_SEND_CHECKS
-- and the M=40 land race on). p0 on (126,147), armour 15, 2 pills; MAST p3 on
-- (126,140). At brain 156 of the run p0 sends a pill to (127,146), next to
-- the tank. Three ticks later the goal turns to flee_to_base #15 (116,141):
-- the tank drives west and stops in the river at about (123.2,148.2). The
-- builder walks back after it and stops on (124,148): (123,148) is river,
-- he cannot walk river, and the tank is 0.8 squares away (outside the
-- 128 wu home box). A p3 shell lands on him at brain 276 (ev8[9]).
--
-- THE MAP, maps/refit_tripnav_g45ffd_on.map (the same file as
-- refit_ffdrop_g45's), is g45's whole field at engine 181600 (brain 90800)
-- from the series' brainrec.btr (debug series
-- 20261216_142043_1_hvm19g45bcb_HELMp01_L, part 18, Bobs Country Bunker,
-- seed 12149145, HELM p0-1 vs MAST p2-3).
--
-- THE STATE (engine 181600): every pill's square, owner and armour; every
-- base's owner and stock; the pills in tanks. No pill anger is set: every
-- pill fires at the engine's own calm rate. p0 (HELM GoalHunter, fresh
-- brain) starts on its g45 square with its g45 stocks, builder in the tank.
-- p3 (MAST: the same brain with preset=mast, fresh) starts on its g45
-- square with its g45 stocks and plays freely.
--
-- THE SEED: the GATE seed is 2 (test only, not a design number), as in
-- refit_ffdrop_g45.
--
-- THE STAGING (each one is needed and named here):
--   * p1 (ours) and p2 run the idle brain, never fire, are put back on
--     their g45 square every tick and cannot die. Their builders are
--     refused every order.
--   * p3 runs the real MAST brain (preset=mast) from its g45 square.
--   * both: cfg DOSSIER_SNIPER=false on p0, as in refit_ffdrop_g45. This
--     pair tests the walk back at the plain trip-race values (danger limit
--     0.50, land margin 40), not a new enemy's looser ones.
--   * off only: cfg TRIP_RACE_PROJECT_NAV=false (the knob under test).
--
-- PASS (the script verdict, strict), at the end of the window (RUN_END
-- engine ticks after the start; the off side ends 200 ticks after a death):
--   off (WANT bug): p0 places a pill and its builder dies.
--   on (WANT fix): p0 places a pill AND its builder is alive at the end:
--     no p0 builder death in the window.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=9000 bots=0 ai=yesfull gametype=open seed=2
-- GATE: print2=TRIP_PROJECT_NAV

local TOKENS = "cfg=DOSSIER_SNIPER=false"
local ENEMY  = "preset=mast"
local WANT   = "fix"          -- "bug", "fix" or "explore"
local TAG    = "FFDROP"

local RUN_END = 8000        -- engine ticks after the start
local FAR     = 3                -- a drop this many squares (Chebyshev) or more from the tank is "far"

-- g45 engine 181600. Index = g45 pill #. o = owner seat, 255 = neutral.
-- c = the seat carrying it.
local PILLS = {
  [0] = { x = 143, y = 135, o = 3, a = 15 },
  [1] = { x = 105, y = 126, o = 1, a = 15 },
  [2] = { x = 144, y = 145, o = 1, a = 12 },
  [3] = { x = 141, y = 135, o = 1, a = 15 },
  [4] = { x = 133, y = 119, o = 3, a = 15 },
  [5] = { x = 127, y = 133, o = 2, a = 14 },
  [6] = { x = 125, y = 138, o = 2, a = 11 },
  [7] = { x = 137, y = 137, o = 0, a = 14 },
  [8] = { x = 115, y = 123, o = 2, a = 15 },
  [9] = { x = 146, y = 145, o = 0, a = 0, c = 0 },
  [10] = { x = 148, y = 128, o = 3, a = 15 },
  [11] = { x = 140, y = 137, o = 3, a = 15 },
  [12] = { x = 153, y = 143, o = 3, a = 14 },
  [13] = { x = 147, y = 142, o = 0, a = 0, c = 0 },
  [14] = { x = 108, y = 117, o = 2, a = 15 },
  [15] = { x = 105, y = 117, o = 2, a = 15 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 0, 90, 90, 90 },
  [1] = { 3, 69, 66, 90 },
  [2] = { 3, 90, 89, 90 },
  [3] = { 3, 8, 8, 8 },
  [4] = { 2, 90, 90, 90 },
  [5] = { 3, 14, 4, 22 },
  [6] = { 3, 90, 90, 90 },
  [7] = { 3, 0, 0, 0 },
  [8] = { 2, 0, 0, 0 },
  [9] = { 3, 90, 90, 90 },
  [10] = { 3, 90, 90, 90 },
  [11] = { 0, 71, 10, 90 },
  [12] = { 0, 85, 36, 90 },
  [13] = { 0, 84, 40, 75 },
  [14] = { 3, 47, 20, 90 },
  [15] = { 0, 90, 20, 90 },
}
local TANKS = {
  [0] = { x = 129, y = 148, dir = 200, team = 1 },
  [1] = { x = 122, y = 148, dir = 102, team = 1 },
  [2] = { x = 123, y = 129, dir = 253, team = 2 },
  [3] = { x = 125, y = 137, dir = 101, team = 2 },
}
local STOCKS = {   -- p0 and p3 at brain 90800 (their own ENGINE_DUMP)
  [0] = { armour = 15, shells = 24, mines = 0, trees = 6 },
  [3] = { armour = 40, shells = 12, mines = 1, trees = 10 },
}

local frame, phase, spawned = 0, "setup", {}
local A = { start = nil, pos = nil, hits = 0, died = nil, bkey = nil, outs = 0,
            trip = nil, deaths = {}, far_death = nil, drops = {}, placed = {}, carry = nil }

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

function on_choose_start(g, p) return (p % 4) + 1 end

function can_die(g, kind, n, killer, cause, pill)
  if phase ~= "run" then
    if kind == "tank" or kind == "builder" then return false end
    return nil
  end
  if kind == "tank" and (n == 1 or n == 2) then return false end
  return nil
end

-- The held tanks' builders get no order; p0's and p3's builders work.
function can_build(g, p, action, x, y, n)
  if p == 0 or p == 3 then return nil end
  return false
end

function on_tank_hit(victim, attacker, cause, amount, pill, scripted)
  local g = game
  if victim ~= 0 or phase ~= "run" then return end
  local t = g.tank(0)
  A.hits = A.hits + 1
  g.log(string.format("%s_HIT t=%d (+%s) by=%s pill=%s amount=%s armour=%s at=(%s,%s)", TAG, g.tick(),
    rel(g.tick()), tostring(attacker), tostring(pill and (pill - 1)), tostring(amount),
    tostring(t and t.armour), tostring(t and t.mx), tostring(t and t.my)))
end

function on_tank_killed(g, p, killer, cause, scripted)
  if phase ~= "run" then return end
  g.log(string.format("%s_TANK_DIED t=%d (+%s) p%d killer=%s cause=%s", TAG, g.tick(), rel(g.tick()),
    p, tostring(killer), tostring(cause)))
  if p == 0 and not A.died then A.died = g.tick() end
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if phase ~= "run" or p ~= 0 then return end
  local tr = A.trip
  local d = tr and math.max(math.abs(mx - tr.tx), math.abs(my - tr.ty)) or -1
  A.deaths[#A.deaths + 1] = { t = g.tick(), killer = killer, d = d, carry = tr and tr.carry or -1 }
  g.log(string.format("%s_P0_BUILDER_DIED t=%d (+%s) killer=%s at=(%s,%s) tank_at_send=(%s,%s) dist=%d carried_pill=%s",
    TAG, g.tick(), rel(g.tick()), tostring(killer), tostring(mx), tostring(my),
    tostring(tr and tr.tx), tostring(tr and tr.ty), d, tostring(tr and tr.pill)))
  if tr and tr.pill and d >= FAR and not A.far_death then A.far_death = g.tick() end
end

function on_pill_placed(g, n, p, armour, scripted)
  if phase ~= "run" then return end
  local pl = g.pill(n)
  g.log(string.format("%s_PILL_PLACED t=%d (+%s) #%d by p%d at=(%s,%s)", TAG, g.tick(), rel(g.tick()),
    n - 1, p, tostring(pl and pl.x), tostring(pl and pl.y)))
  if p == 0 then A.placed[#A.placed + 1] = { t = g.tick(), n = n - 1 } end
end

function on_pill_picked_up(g, n, p, scripted)
  if scripted or phase ~= "run" then return end
  g.log(string.format("%s_PICKUP t=%d (+%s) #%d by p%d", TAG, g.tick(), rel(g.tick()), n - 1, p))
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

local function p0_carry(g)
  local n = 0
  for i = 1, 16 do
    local pl = g.pill(i)
    if pl and pl.in_tank and pl.owner == 0 then n = n + 1 end
  end
  return n
end

-- p0's builder: log each state / square change. A trip starts when he
-- leaves the tank: keep the tank's square and whether a pill went out.
local function track_builder(g, tick, rt, m0)
  local b = g.builder(0)
  if not b then return end
  local key = string.format("%s|%d|%d|%s", b.state, b.mx or 0, b.my or 0, tostring(b.job))
  if key ~= A.bkey then
    local was = A.bkey or ""
    A.bkey = key
    if b.state == "going" and not was:find("^going") then
      A.outs = A.outs + 1
      A.trip = { t = tick, tx = m0.mx, ty = m0.my, pill = (b.job == "pill"), far = 0 }
      g.log(string.format("%s_SEND t=%d (+%d) tank=(%d,%d) job=%s armour=%d carry=%d", TAG, tick, rt,
        m0.mx, m0.my, tostring(b.job), m0.armour, p0_carry(g)))
    end
    if A.trip and b.mx then
      local d = math.max(math.abs(b.mx - A.trip.tx), math.abs(b.my - A.trip.ty))
      if d > A.trip.far then A.trip.far = d end
    end
    g.log(string.format("%s_BUILDER t=%d (+%d) state=%s at=(%d,%d) job=%s", TAG, tick, rt,
      b.state, b.mx or 0, b.my or 0, tostring(b.job)))
  end
end

function on_tick(g, tick)
  frame = frame + 1
  for _, p in ipairs({ 1, 2 }) do
    if not spawned[p] and frame >= 2 * p then
      spawned[p] = true
      g.spawn_bot{ slot = p, name = "held p" .. p, brain = "idle", team = TANKS[p].team, start = (p % 4) + 1 }
    end
  end
  for _, p in ipairs({ 1, 2 }) do if not g.tank(p) then return end end
  if phase == "setup" then
    if frame >= 20 then for _, p in ipairs({ 1, 2 }) do hold(g, p) end end
    if frame == 30 then set_world(g) end
    if frame == 40 then
      local u, err = g.spawn_bot{ slot = 0, name = "HELM p0", team = 1, start = 1,
                                  init = g.init_tokens(TOKENS) }
      if u == nil then g.log(TAG .. " spawn_bot(p0) failed: " .. tostring(err)) end
      u, err = g.spawn_bot{ slot = 3, name = "MAST p3", team = 2, start = 4,
                            init = g.init_tokens(ENEMY) }
      if u == nil then g.log(TAG .. " spawn_bot(p3) failed: " .. tostring(err)) end
      phase = "wait"
    end
    return
  end
  for _, p in ipairs({ 1, 2 }) do hold(g, p) end
  local m0, m3 = g.tank(0), g.tank(3)
  if not (m0 and m3) then return end
  if phase == "wait" then
    set_world(g)
    for _, p in ipairs({ 0, 3 }) do
      local s = TANKS[p]
      g.teleport(p, s.x, s.y, s.dir); g.set_speed(p, 0)
      g.set_stocks(p, STOCKS[p])
    end
    A.start = g.tick()
    g.log(string.format("%s_START t=%d p0=(%d,%d) p3=(%d,%d) want=%s tokens=%s", TAG, A.start,
      TANKS[0].x, TANKS[0].y, TANKS[3].x, TANKS[3].y, WANT, TOKENS))
    phase = "run"
    return
  end
  if phase ~= "run" then return end
  local rt = tick - A.start
  if not m0.dead then
    local key = m0.mx * 256 + m0.my
    if key ~= A.pos then
      A.pos = key
      g.log(string.format("%s_POS +%d p0=(%d,%d) arm=%d sh=%d tr=%d carry=%d p3=(%s,%s)", TAG, rt, m0.mx, m0.my,
        m0.armour, m0.shells, m0.trees, p0_carry(g), tostring(m3.mx), tostring(m3.my)))
    end
    track_builder(g, tick, rt, m0)
  end
  local d1 = A.deaths[1]
  local done = rt >= RUN_END or (WANT == "bug" and d1 and tick - d1.t >= 200)
               or (A.died and tick - A.died >= 200)
  if done then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local ds = {}
  for _, d in ipairs(A.deaths) do
    ds[#ds + 1] = string.format("+%s/d%d/%s", rel(d.t), d.d, tostring(d.killer))
  end
  local s = string.format("outs=%d builder_deaths=%d [%s] far_death=%s placed=%d tank_died=%s hits=%d carry_end=%d",
    A.outs, #A.deaths, table.concat(ds, " "), rel(A.far_death), #A.placed, rel(A.died), A.hits, p0_carry(g))
  g.log(string.format("%s_END t=%d (+%s)", TAG, g.tick(), rel(g.tick())))
  g.log(TAG .. "_RESULT " .. s)
  local placed, dead = #A.placed > 0, #A.deaths > 0
  if WANT == "bug" then
    return placed and dead, (placed and dead and "pill placed, builder killed (the bug shows): "
                             or "no placed-then-killed builder: ") .. s
  end
  return placed and not dead, (placed and not dead and "pill placed, builder alive at the end: "
                               or "not placed, or builder died: ") .. s
end
