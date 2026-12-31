-- refit_goto_river_off -- ORDER_GOTO_DRY_LAND off (the old rule): expected to fail;
--   p0 holds a go-there order on a river square and never moves.
-- REFIT pair refit_goto_river_off / refit_goto_river (2026-12-19).
--
-- THE CASE, hvm22 r02_g48_bcb, p0 (HELM), stood still from brain 93148
-- (engine 186296, 31.0 min) to the end of the game (about 4.4 min; the
-- seizure scan split it at minutes 31.05, 31.93 and 33.40). HELM p1 shot at
-- MAST p3 on the river west of pill #13. Three of p1's shells ran their full
-- range onto deep sea (94,135), and the server's three-shot detector sent
-- "!goto 94 135 99 131" as an order from p1 (brain 92722). p0 took it
-- (goto_tile). No route reaches deep sea, so ORDER_GOTO_RETARGET_UNREACHABLE
-- swapped it for the nearest square the route search reached: the river
-- square (95,136). p0 drove there with no boat and held (brain 93148). When
-- the order ended (ORDER_REL brain 93648) the goto_tile goal stayed: in
-- water init.lua runs no goal selection, and the route to the tank's own
-- square (PF_PATH next=(95,136)) counts as routing, so escape_water never
-- ran. The river drained the shells to 0; the tank sat on (95,136) with its
-- builder in the tank until the tick limit.
--
-- THE MAP, maps/refit_goto_river_off.map (the pair's maps are the same file), is g48's
-- whole field at engine 185444 (brain 92722) from the brain recording
-- (rerun of g48, same command line and seeds, debug series
-- 20261219_151652_1_hvm22_g48_rerun part 18, Bob's Country Bunker, seed 12149248, HELM p0-1
-- vs MAST p2-3). Its terrain midpoint is (126,126), so the squares here are
-- the game's.
--
-- THE STATE (engine 185444): every pill's square, owner and armour; every
-- base's owner and stock; carried pills in their carrier's tank.
-- The order moment, 14 s before the stand-still: pill #13 is p0's
-- (106,135) and the boat on (96,136) is gone, as in g48 when the shells
-- landed. A copy from 30 s before (engine 183300) still has that boat:
-- p0 takes it, reaches the order square afloat and never stands.
-- Nothing about pill health, anger or damage is scripted after the start.
--
-- THE STAGING (each one is needed and named here):
--   * p0 (HELM GoalHunter, fresh brain) starts on (101,137) dir 191,
--     its g48 square when the order came (engine 185444), with its g48
--     stocks there (armour 40, shells 24, mines 0, trees 6,
--     its carried pills), builder in the tank.
--   * p1 (our ally, the shooter) and p2 run the idle brain, never fire, are
--     put back on their squares every tick and cannot die. p1 stands on
--     (99,131), its g48 square when its shells landed.
--   * p3 (enemy, idle brain, never fires) starts on (97,137) with armour 25
--     and 0 shells: in g48 it sat at (95,137) with armour 25, 0 shells, in
--     the fight with p0 and p1, and p0 killed it on (97,137) at brain 92790.
--     So p0 is in a fight when the order comes, as in g48 (busy=nil). p3 is
--     free until it dies; then it is held on (148,116), its g48 square after
--     the respawn.
--   * THE ORDER: ORDER_WAIT engine ticks after the start the script posts
--     three of p1's shells as landed on deep sea (94,135), 40 ticks apart
--     (game.shell_expired, the test hook three_shots_go_there uses). That is
--     the order g48's p0 got: "!goto 94 135 99 131".
--   * off only: cfg ORDER_GOTO_DRY_LAND=false (the knob of the fix).
--
-- THE CHECK (script verdict). A river stand: p0's tank on a river square
-- with no boat. It restarts when the tank changes square.
--   FAIL: one river stand lasts STALL_LIMIT engine ticks (30 s).
--   FAIL: p0 never came within 2 squares of (94,135) (not staged).
--   PASS: no river stand reaches STALL_LIMIT within RUN_END engine ticks of
--   the third shell, and p0 took the order.
--   refit_goto_river_off (ORDER_GOTO_DRY_LAND=false, the old rule) is
--   expected to fail. refit_goto_river (HELM defaults) must pass and log
--   ORDER_GOTO_DRY_LAND (gate print2).
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=12000 bots=0 ai=yesfull gametype=open seed=12149248
-- GATE: expect=fail ORDER_GOTO_DRY_LAND=false (the old rule): p0 holds the order on a river square (g48 (95,136), here (95,134))
-- GATE: print2_not=ORDER_GOTO_DRY_LAND\st=

local TOKENS = "cfg=ORDER_GOTO_DRY_LAND=false"
local TAG    = "GTR"

local ME          = 0
local SHOOTER     = 1
local ENEMY       = 3
local RUN_END     = 9000    -- engine ticks after the third shell
local STALL_LIMIT = 3000         -- engine ticks: one river stand this long is the stall
local ORDER_WAIT  = 300          -- engine ticks after the start before the first shell
local GAP         = 40           -- engine ticks between the shells
local TX, TY      = 94, 135      -- g48's order square (deep sea)

-- g48 engine 185444. Index = g48 pill #. o = owner seat, 255 = neutral.
-- c = the seat carrying it.
local PILLS = {
  [0] = { x = 110, y = 133, o = 0, a = 15 },
  [1] = { x = 105, y = 126, o = 0, a = 15 },
  [2] = { x = 109, y = 123, o = 0, a = 0, c = 0 },
  [3] = { x = 138, y = 141, o = 1, a = 15 },
  [4] = { x = 114, y = 138, o = 0, a = 15 },
  [5] = { x = 114, y = 120, o = 1, a = 15 },
  [6] = { x = 133, y = 119, o = 0, a = 15 },
  [7] = { x = 147, y = 148, o = 1, a = 15 },
  [8] = { x = 101, y = 126, o = 1, a = 15 },
  [9] = { x = 123, y = 131, o = 0, a = 0, c = 0 },
  [10] = { x = 104, y = 130, o = 0, a = 15 },
  [11] = { x = 101, y = 129, o = 1, a = 15 },
  [12] = { x = 100, y = 126, o = 1, a = 15 },
  [13] = { x = 106, y = 135, o = 0, a = 15 },
  [14] = { x = 131, y = 142, o = 1, a = 15 },
  [15] = { x = 107, y = 134, o = 0, a = 12 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 0, 90, 90, 90 },
  [1] = { 0, 90, 90, 90 },
  [2] = { 0, 90, 90, 90 },
  [3] = { 1, 90, 82, 90 },
  [4] = { 0, 90, 90, 90 },
  [5] = { 1, 90, 76, 90 },
  [6] = { 0, 90, 90, 90 },
  [7] = { 0, 90, 90, 90 },
  [8] = { 0, 90, 90, 90 },
  [9] = { 0, 90, 90, 90 },
  [10] = { 0, 90, 90, 90 },
  [11] = { 2, 64, 51, 90 },
  [12] = { 2, 90, 90, 90 },
  [13] = { 0, 90, 52, 90 },
  [14] = { 1, 90, 84, 90 },
  [15] = { 0, 90, 78, 90 },
}
local TANKS = {
  [0] = { x = 101, y = 137, dir = 191, team = 1 },
  [1] = { x = 99, y = 131, dir = 149, team = 1 },
  [2] = { x = 136, y = 106, dir = 222, team = 2 },
  [3] = { x = 97, y = 137, dir = 64, team = 2 },
}
local P0 = { armour = 40, shells = 24, mines = 0, trees = 6 }

local frame, phase, spawned = 0, "setup", {}
local A = { start = nil, shots = nil, third = nil, pos = nil, stand_key = nil, stand_t = nil,
            stands = 0, max_stand = 0, near = nil, died = nil, moves = 0, bstate = nil }

local function rel(t) return (A.third and t) and tostring(t - A.third) or "-" end

function on_choose_start(g, p) return (p % 4) + 1 end

function can_die(g, kind, n, killer, cause, pill)
  if phase ~= "run" then
    if kind == "tank" or kind == "builder" then return false end
    return nil
  end
  if kind == "tank" and n ~= ME and n ~= ENEMY then return false end
  return nil
end

function can_build(g, p, action, x, y, n)
  if p == ME and phase == "run" then return nil end
  return false
end

function on_tank_killed(g, p, killer, cause, scripted)
  if phase == "run" and p == ENEMY and not A.enemy_dead then
    A.enemy_dead = g.tick()
    HELD[#HELD + 1] = ENEMY
    TANKS[ENEMY] = { x = 148, y = 116, dir = TANKS[ENEMY].dir, team = 2 }
    g.log(string.format("%s_P3_DIED t=%d (+%s) killer=p%s cause=%s", TAG, g.tick(), rel(g.tick()),
      tostring(killer), tostring(cause)))
    return
  end
  if phase ~= "run" or p ~= ME or A.died then return end
  A.died = g.tick()
  g.log(string.format("%s_TANK_DIED t=%d (+%s) cause=%s", TAG, g.tick(), rel(g.tick()), tostring(cause)))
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

local HELD = { 1, 2 }
local SPAWN = { 1, 2, 3 }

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
  for _, p in ipairs(SPAWN) do
    if not spawned[p] and frame >= 2 * (p + 1) then
      spawned[p] = true
      g.spawn_bot{ slot = p, name = "held p" .. p, brain = "idle", team = TANKS[p].team, start = (p % 4) + 1 }
    end
  end
  if frame <= 400 then
    for p = 0, 3 do if spawned[p] then g.set_team(p, TANKS[p].team) end end
  end
  for _, p in ipairs(SPAWN) do if not g.tank(p) then return end end
  if phase == "setup" then
    if frame >= 20 then for _, p in ipairs(SPAWN) do hold(g, p) end end
    if frame == 30 then set_world(g) end
    if frame == 40 then
      spawned[ME] = true
      local u, err = g.spawn_bot{ slot = ME, name = "HELM p0", team = 1, start = 1,
                                  init = g.init_tokens(TOKENS) }
      if u == nil then g.log(TAG .. " spawn_bot(p0) failed: " .. tostring(err)) end
      phase = "wait_p0"
    end
    return
  end
  local m = g.tank(ME)
  if phase == "wait_p0" then
    for _, p in ipairs(SPAWN) do hold(g, p) end
    if not m then return end
    set_world(g)
    local s = TANKS[ME]
    g.teleport(ME, s.x, s.y, s.dir); g.set_speed(ME, 0)
    g.set_stocks(ME, P0)
    for _, p in ipairs(HELD) do g.set_stocks(p, { shells = 0 }) end
    g.set_stocks(ENEMY, { armour = 25, shells = 0 })
    A.start = g.tick()
    g.log(string.format("%s_START t=%d p0=(%d,%d) arm=%d sh=%d tr=%d allied01=%s tokens=%s", TAG,
      A.start, s.x, s.y, P0.armour, P0.shells, P0.trees, tostring(g.allied(0, 1)), TOKENS))
    phase = "run"
    return
  end
  if phase ~= "run" then return end
  for _, p in ipairs(HELD) do hold(g, p) end
  -- THE ORDER: three of p1's shells landed on (TX,TY).
  if not A.shots and tick - A.start >= ORDER_WAIT then
    A.shots = { tick, tick + GAP, tick + 2 * GAP }
    A.third = tick + 2 * GAP
  end
  if A.shots then
    for i = 1, 3 do
      local ft = A.shots[i]
      if ft and tick >= ft then
        local ok, code, detail = g.shell_expired(SHOOTER, TX, TY, ft)
        A.shots[i] = false
        g.log(string.format("%s_SHELL t=%d #%d p%d on (%d,%d) ok=%s %s %s", TAG, tick, i, SHOOTER, TX, TY,
          tostring(ok), tostring(code), tostring(detail)))
      end
    end
  end
  local b = g.builder(ME)
  local bs = b and b.state or "none"
  if bs ~= A.bstate then
    A.bstate = bs
    g.log(string.format("%s_BUILDER +%s state=%s at=(%s,%s)", TAG, rel(tick), bs, tostring(b and b.mx),
      tostring(b and b.my)))
  end
  if m and not m.dead then
    local key = m.mx * 256 + m.my
    if key ~= A.pos then
      A.pos = key
      A.moves = A.moves + 1
      g.log(string.format("%s_POS +%s (%d,%d) tile=%s boat=%s arm=%d sh=%d tr=%d builder=%s", TAG, rel(tick),
        m.mx, m.my, tostring(g.map_tile(m.mx, m.my)), tostring(m.boat), m.armour, m.shells, m.trees, bs))
    end
    if A.third and not A.near and math.max(math.abs(m.mx - TX), math.abs(m.my - TY)) <= 2 then
      A.near = tick
      g.log(string.format("%s_NEAR +%s (%d,%d) within 2 of the order square", TAG, rel(tick), m.mx, m.my))
    end
  end
  local river = m and not m.dead and not m.boat and g.map_tile(m.mx, m.my) == g.TERRAIN.river
  if river and A.third then
    local key = m.mx * 256 + m.my
    if A.stand_key ~= key then
      A.stand_key, A.stand_t = key, tick
      A.stands = A.stands + 1
      g.log(string.format("%s_RIVER_STAND +%s tank on river (%d,%d) no boat sh=%d builder %s", TAG, rel(tick),
        m.mx, m.my, m.shells, bs))
    end
    local held = tick - A.stand_t
    if held > A.max_stand then A.max_stand = held end
    if held > 0 and held % 1000 == 0 then
      g.log(string.format("%s_RIVER_HELD +%s %d ticks on (%d,%d) sh=%d spd=%s builder %s", TAG, rel(tick),
        held, m.mx, m.my, m.shells, tostring(m.speed), bs))
    end
    if held >= STALL_LIMIT then
      A.stalled = { mx = m.mx, my = m.my, sh = m.shells }
      finish(g)
      return
    end
  elseif A.stand_key then
    g.log(string.format("%s_RIVER_END +%s after %d ticks, tank (%s,%s)", TAG, rel(tick), tick - A.stand_t,
      tostring(m and m.mx), tostring(m and m.my)))
    A.stand_key = nil
  end
  if A.third and (tick - A.third >= RUN_END or (A.died and tick - A.died >= 100)) then
    finish(g)
  end
end

VERDICT_CHECK = function(g)
  local m = g.tank(ME)
  local s = string.format("near=%s stands=%d max_stand=%d moves=%d died=%s end=(%s,%s) sh=%s",
    rel(A.near), A.stands, A.max_stand, A.moves, rel(A.died), tostring(m and m.mx), tostring(m and m.my),
    tostring(m and m.shells))
  g.log(string.format("%s_END t=%d (+%s)", TAG, g.tick(), rel(g.tick())))
  g.log(TAG .. "_RESULT " .. s)
  if A.stalled then
    return false, string.format("p0 stood on river (%d,%d) %d ticks after the order; %s",
      A.stalled.mx, A.stalled.my, STALL_LIMIT, s)
  end
  if not A.near then return false, "not staged: p0 never went to the order square; " .. s end
  if A.died then return false, "p0 died; " .. s end
  return true, s
end
