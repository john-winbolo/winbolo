-- refit_pp_hold_river_off -- ATTACK_PP_HOLD_ASHORE off (the old rule): expected to fail, the
--   tank holds on river with its builder out and never moves.
-- REFIT pair refit_pp_hold_river_off / refit_pp_hold_river (2026-12-19).
--
-- THE CASE, hvm20 r01_g50_bcb, p1 (HELM), brain 97164 (engine 194328,
-- 32.4 min), stood still 13.7 min. p1 drives south down column 143 to take
-- MAST pill #13 (125,132). At brain 97082 the builder goes out to farm the
-- tree on (145,150). At brain 97163 the tank stalls on river (143,149)
-- (SETUP_WATER river_stall -> plan again), so the substate is plan_position.
-- The builder is out, so PP_HOLD_LGM holds the tank, and it brakes on river
-- (144,150) with no boat. The builder stops on (145,150): he walks only onto
-- squares a man can stand on, and he enters a tank on a river square only
-- when it is on a boat. In water, init.lua skips goal selection, so the
-- stranded and frozen-builder checks never run. Nobody moves; the river
-- drains the shells and mines to 0.
--
-- THE MAP, maps/refit_pp_hold_river_off.map (the pair's maps are the same file), is g50's
-- whole field at engine 193900 (brain 96950) from the series' brainrec.btr
-- (debug series 20261218_045958_1 part 19, Bob's Country Bunker, seed
-- 12149150, HELM p0-1 vs MAST p2-3).
--
-- THE STATE (engine 193900, brain 96950; p1 picked attack_pill #13 at
-- brain 96621): every pill's square, owner and armour; every base's owner
-- and stock; pill #11 carried by p1. p1 (HELM GoalHunter, fresh brain)
-- has armour 40, shells 30, mines 33, trees 7 (player1.jsonl).
--
-- THE START is the moment of the stall (2026-12-30). p1 starts on (143,148),
-- its builder is sent to the tree on (145,150), and as soon as he is out the
-- tank is put on the river square (144,150), stopped, with no boat: where g50
-- stood. Nothing is scripted after that. The arena first started on (140,137)
-- and let the bot drive to the river on its own, but any small change of its
-- standoff point sent it down another road and no river hold ever came.
--
-- STAGING (REFIT rule 7): cfg=TEST_FORCE_GOAL=attack_pill:125:132 pins p1's
-- goal to #13 (g50's goal). p0, p2 and p3 run the idle brain, never fire,
-- are put back on their g50 squares every tick and cannot die. p1's builder
-- works; every other builder order is refused.
--
-- THE CHECK (script verdict). A river hold: p1's tank on a river square
-- with no boat while its builder is out of the tank. The hold restarts when
-- the tank changes square.
--   FAIL: one river hold lasts STALL_LIMIT engine ticks (30 s).
--   FAIL: no river hold within RUN_END (not staged).
--   PASS: every river hold ends (tank ashore or builder back in the tank)
--   before STALL_LIMIT. The run goes on to RUN_END.
--   refit_pp_hold_river_off (ATTACK_PP_HOLD_ASHORE=false, the old rule) is
--   expected to fail. refit_pp_hold_river (HELM defaults) must pass and log
--   PP_HOLD_ASHORE (gate print2).
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=10000 bots=0 ai=yesfull gametype=open seed=12149150
-- GATE: expect=fail ATTACK_PP_HOLD_ASHORE=false (the old rule): p1 holds on river, builder cannot reach it
-- GATE: print2_not=PP_HOLD_ASHORE\st=

local TOKENS = "cfg=TEST_FORCE_GOAL=attack_pill:125:132;cfg=ATTACK_PP_HOLD_ASHORE=false"
local TAG    = "PPHR"

local RUN_END     = 9000     -- engine ticks after the start
local STALL_LIMIT = 3000       -- engine ticks: one river hold this long is the stall

-- g50 engine 193900. Index = g50 pill #. o = owner seat, 255 = neutral.
-- c = the seat carrying it.
local PILLS = {
  [0] = { x = 125, y = 142, o = 1, a = 15 },
  [1] = { x = 119, y = 139, o = 2, a = 15 },
  [2] = { x = 116, y = 124, o = 2, a = 15 },
  [3] = { x = 123, y = 130, o = 1, a = 12 },
  [4] = { x = 122, y = 133, o = 2, a = 15 },
  [5] = { x = 117, y = 121, o = 0, a = 12 },
  [6] = { x = 119, y = 119, o = 0, a = 15 },
  [7] = { x = 107, y = 108, o = 0, a = 15 },
  [8] = { x = 115, y = 117, o = 1, a = 7 },
  [9] = { x = 122, y = 144, o = 1, a = 15 },
  [10] = { x = 104, y = 116, o = 2, a = 14 },
  [11] = { x = 136, y = 122, o = 1, a = 0, c = 1 },
  [12] = { x = 112, y = 120, o = 3, a = 15 },
  [13] = { x = 125, y = 132, o = 2, a = 15 },
  [14] = { x = 118, y = 112, o = 0, a = 15 },
  [15] = { x = 125, y = 130, o = 0, a = 15 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 0, 20, 20, 20 },
  [1] = { 1, 62, 48, 90 },
  [2] = { 1, 85, 47, 90 },
  [3] = { 0, 90, 90, 90 },
  [4] = { 1, 90, 90, 90 },
  [5] = { 1, 90, 34, 75 },
  [6] = { 0, 90, 89, 90 },
  [7] = { 0, 90, 90, 90 },
  [8] = { 0, 90, 90, 90 },
  [9] = { 1, 8, 8, 8 },
  [10] = { 0, 4, 4, 4 },
  [11] = { 2, 90, 49, 90 },
  [12] = { 2, 69, 23, 90 },
  [13] = { 2, 90, 90, 90 },
  [14] = { 1, 55, 1, 90 },
  [15] = { 2, 90, 90, 90 },
}
local TANKS = {
  [0] = { x = 117, y = 111, dir = 72, team = 1 },
  [1] = { x = 143, y = 148, dir = 128, team = 1 },
  [2] = { x = 110, y = 126, dir = 21, team = 2 },
  [3] = { x = 103, y = 116, dir = 20, team = 2 },
}
local TREE  = { 145, 150 }    -- the tree the builder is sent to
local RIVER = { 144, 150 }    -- g50's stall square
local P1 = { armour = 40, shells = 30, mines = 33, trees = 7 }

local frame, phase, spawned = 0, "setup", {}
local A = { start = nil, pos = nil, bstate = nil, hold_key = nil, hold_t = nil,
            holds = 0, max_hold = 0, ended = nil, died = nil }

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

local function finish(g)
  phase = "done"
  local ok, why = VERDICT_CHECK(g)
  verdict(ok, why)
end

function on_tick(g, tick)
  frame = frame + 1
  for _, p in ipairs({ 0, 2, 3 }) do
    if not spawned[p] and frame >= 2 * (p + 1) then
      spawned[p] = true
      g.spawn_bot{ slot = p, name = "held p" .. p, brain = "idle", team = TANKS[p].team, start = (p % 4) + 1 }
    end
  end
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
    A.start = g.tick()
    g.log(string.format("%s_START t=%d p1=(%d,%d) arm=%d sh=%d mn=%d tr=%d allied01=%s", TAG,
      A.start, s.x, s.y, P1.armour, P1.shells, P1.mines, P1.trees, tostring(g.allied(0, 1))))
    phase = "run"
    g.builder_order(1, "trees", TREE[1], TREE[2])
    return
  end
  if phase ~= "run" then return end
  for _, p in ipairs({ 0, 2, 3 }) do hold(g, p) end
  local rt = tick - A.start
  local b = g.builder(1)
  local bs = b and b.state or "none"
  if not A.on_river and m1 and not m1.dead then
    if bs ~= "in_tank" and bs ~= "none" then
      A.on_river = true
      g.teleport(1, RIVER[1], RIVER[2], TANKS[1].dir)
      g.set_boat(1, false)   -- a teleport to water gives a boat
      m1 = g.tank(1)
    end
    g.set_speed(1, 0)
  end
  if m1 and not m1.dead then
    local key = m1.mx * 256 + m1.my
    if key ~= A.pos then
      A.pos = key
      g.log(string.format("%s_POS +%d (%d,%d) tile=%s boat=%s sh=%d mn=%d tr=%d builder=%s", TAG, rt, m1.mx,
        m1.my, tostring(g.map_tile(m1.mx, m1.my)), tostring(m1.boat), m1.shells, m1.mines, m1.trees, bs))
    end
  end
  if bs ~= A.bstate then
    A.bstate = bs
    g.log(string.format("%s_BUILDER +%d state=%s at=(%s,%s) job=%s", TAG, rt, bs, tostring(b and b.mx),
      tostring(b and b.my), tostring(b and b.job)))
  end
  local river = m1 and not m1.dead and not m1.boat and g.map_tile(m1.mx, m1.my) == g.TERRAIN.river
  local out = bs ~= "in_tank" and bs ~= "none"
  if river and out then
    local key = m1.mx * 256 + m1.my
    if A.hold_key ~= key then
      if A.hold_key then
        g.log(string.format("%s_RIVER_MOVE +%d held %d ticks, now (%d,%d)", TAG, rt, tick - A.hold_t, m1.mx, m1.my))
      end
      A.hold_key, A.hold_t = key, tick
      A.holds = A.holds + 1
      g.log(string.format("%s_RIVER_HOLD +%d tank on river (%d,%d) no boat, builder %s at (%s,%s) sh=%d mn=%d",
        TAG, rt, m1.mx, m1.my, bs, tostring(b and b.mx), tostring(b and b.my), m1.shells, m1.mines))
    end
    local held = tick - A.hold_t
    if held > A.max_hold then A.max_hold = held end
    if held > 0 and held % 1000 == 0 then
      g.log(string.format("%s_RIVER_HELD +%d %d ticks on (%d,%d) sh=%d mn=%d builder %s at (%s,%s)", TAG, rt,
        held, m1.mx, m1.my, m1.shells, m1.mines, bs, tostring(b and b.mx), tostring(b and b.my)))
    end
    if held >= STALL_LIMIT then
      A.stalled = { mx = m1.mx, my = m1.my, at = A.hold_t, sh = m1.shells, mn = m1.mines }
      finish(g)
      return
    end
  elseif A.hold_key then
    local why = (not river) and "tank ashore" or "builder in tank"
    if m1 and m1.dead then why = "tank dead" end
    g.log(string.format("%s_RIVER_END +%d after %d ticks: %s, tank (%s,%s) builder %s", TAG, rt,
      tick - A.hold_t, why, tostring(m1 and m1.mx), tostring(m1 and m1.my), bs))
    A.hold_key = nil
    A.ended = A.ended or tick
    A.end_why = A.end_why or why
  end
  if rt >= RUN_END or (A.died and tick - A.died >= 100) then
    finish(g)
  end
end

VERDICT_CHECK = function(g)
  local m1 = g.tank(1)
  local s = string.format("holds=%d max_hold=%d first_end=%s why=%s died=%s sh=%s",
    A.holds, A.max_hold, rel(A.ended), tostring(A.end_why), rel(A.died), tostring(m1 and m1.shells))
  g.log(string.format("%s_END t=%d (+%s)", TAG, g.tick(), rel(g.tick())))
  g.log(TAG .. "_RESULT " .. s)
  if A.stalled then
    return false, string.format("p1 stood on river (%d,%d) %d ticks with its builder out; %s",
      A.stalled.mx, A.stalled.my, STALL_LIMIT, s)
  end
  if A.holds == 0 then return false, "not staged: no river hold; " .. s end
  if A.died then return false, "p1 died; " .. s end
  return true, s
end
