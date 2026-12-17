-- refit_converge_g42b_off -- the charge as it was (the BEFORE run: STANDOFF_CONVERGE_CHARGE,
--   SHOT_CHECK_SPAWN_SQUARE and SHOT_TRACK_NO_STALE_MATCH off).
-- REFIT pair refit_converge_g42b_off / refit_converge_g42b_on (2026-12-16).
--
-- Andrew, Dec 16 2026, on hvm18 g42 p0 at brain 6702-7054: "why didn't
-- he go right on the standoff and correct when going from setup ->
-- standoff".
--
-- THE CASE, g42 p0 from brain 6702 (engine 13404). Pill #0 (139,136) is
-- neutral with armour 1. The take planned standoff point (140.02,129.12)
-- and approach (140.2,126.9). The charge drove the hull straight south at
-- x 140.22 and never moved onto x 140.02. p0 fired 7 shells (brain 6975 to
-- 7053). Each landed on the building at (140,131) or the half building at
-- (140,132). At 7054 the kill lock swerved p0 away with pill #0 alive.
-- From the exact standoff point a shell runs down column 139 and hits
-- pill #0 (checked on g42's terrain at each shot).
--
-- THE MAP, maps/refit_converge_g42b_off.map (the pair's maps are the same file), is g42's
-- whole field at engine 13400 (brain 6700) from the series' brainrec.btr
-- (debug series 20261216_111023_1_hvm18g42bcb_HELMp01_L, Bobs Country
-- Bunker, seed 12149142, HELM p0-1 vs MAST p2-3).
--
-- THE STATE (engine 13400): every pill's square, owner and armour; every
-- base's owner and stock. Pill #8 is in p3's tank. No pill anger is set:
-- every pill fires at the engine's own calm rate. p0 (HELM GoalHunter, fresh
-- brain) starts on (136,123) dir 236, armour 40, shells 25, mines 0,
-- trees 16, no pill, builder in the tank.
--
-- THE OTHER TANKS p1 (ours), p2 and p3 run the idle brain, never fire, are
-- put back on their square every tick and cannot die. Every builder order is
-- refused, p0's too: in g42 p0's builder stayed in the tank for the play.
--
-- THE STAGING (a plain copy of the state did not show the play):
--   * cfg ATTACK_RUSH_MAX_ANGER=-1 and cfg PPT_HEALTH_THRESHOLD=1. In g42
--     pill #0's anger was 0.43. That refused the kill_hardline rush and
--     forced the shielded take (ANGRY_PILL), so the take planned a standoff
--     point. The pill is calm here, so these two knobs stand in for that
--     anger. The plan then matches g42: standoff point (140.02,129.12),
--     approach (140.2,126.9).
--
-- PASS (the script verdict), within RUN_END engine ticks of the start:
--   bug (refit_converge_g42b_off): a p0 shell hits the building at
--     (140,131) or the half building at (140,132) while pill #0 is alive.
--   fix (refit_converge_g42b_on): pill #0 dies, p0 does not die first, and
--     no shell hits (140,131) or (140,132) before that.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=6000 bots=0 ai=yesfull gametype=open seed=12149142
-- GATE: print2=SWERVE_ENTER

local TOKENS = "cfg=ATTACK_RUSH_MAX_ANGER=-1;cfg=PPT_HEALTH_THRESHOLD=1;cfg=SHOT_CHECK_SPAWN_SQUARE=false;cfg=STANDOFF_CONVERGE_CHARGE=false;cfg=SHOT_TRACK_NO_STALE_MATCH=false"
local WANT   = "bug"          -- "bug" or "fix"
local TAG    = "CONVERGE"

local RUN_END = 2000          -- engine ticks after the start
local GOAL_PILL = 0                -- g42 pill #0 (139,136), neutral, armour 1

-- g42 engine 13400. Index = g42 pill #. o = owner seat, 255 = neutral.
-- c = the seat carrying it.
local PILLS = {
  [0] = { x = 139, y = 136, o = 255, a = 1 },
  [1] = { x = 117, y = 135, o = 255, a = 15 },
  [2] = { x = 128, y = 147, o = 255, a = 15 },
  [3] = { x = 131, y = 130, o = 255, a = 15 },
  [4] = { x = 147, y = 119, o = 255, a = 15 },
  [5] = { x = 138, y = 118, o = 255, a = 15 },
  [6] = { x = 150, y = 146, o = 255, a = 15 },
  [7] = { x = 153, y = 142, o = 255, a = 15 },
  [8] = { x = 107, y = 106, o = 3, a = 0, c = 3 },
  [9] = { x = 118, y = 124, o = 255, a = 15 },
  [10] = { x = 125, y = 106, o = 255, a = 15 },
  [11] = { x = 137, y = 106, o = 255, a = 15 },
  [12] = { x = 107, y = 141, o = 255, a = 15 },
  [13] = { x = 105, y = 119, o = 255, a = 15 },
  [14] = { x = 125, y = 138, o = 255, a = 15 },
  [15] = { x = 101, y = 132, o = 255, a = 12 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 0, 90, 74, 90 },
  [1] = { 0, 50, 80, 90 },
  [2] = { 0, 90, 70, 90 },
  [3] = { 0, 90, 90, 90 },
  [4] = { 0, 90, 90, 90 },
  [5] = { 3, 90, 90, 90 },
  [6] = { 3, 90, 90, 90 },
  [7] = { 1, 90, 90, 90 },
  [8] = { 1, 90, 90, 90 },
  [9] = { 3, 88, 85, 90 },
  [10] = { 3, 90, 90, 90 },
  [11] = { 2, 90, 90, 90 },
  [12] = { 2, 90, 90, 90 },
  [13] = { 2, 10, 67, 90 },
  [14] = { 3, 90, 77, 90 },
  [15] = { 1, 90, 90, 90 },
}
local TANKS = {
  [0] = { x = 136, y = 123, dir = 236, team = 1 },
  [1] = { x = 132, y = 116, dir = 0, team = 1 },
  [2] = { x = 107, y = 127, dir = 0, team = 2 },
  [3] = { x = 127, y = 115, dir = 0, team = 2 },
}
local P0 = { armour = 40, shells = 25, mines = 0, trees = 16 }

local frame, phase, spawned = 0, "setup", {}
local A = { start = nil, pos = nil, hits = 0, dmg = 0, died = nil, kill = nil, pick = nil, parm = nil }

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

function on_choose_start(g, p) return (p % 4) + 1 end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" and n ~= 0 then return false end
  if kind == "tank" and n == 0 and phase ~= "run" then return false end
  return nil
end

-- Every builder order is refused, p0's too: in g42 p0's builder stayed in
-- the tank through the whole play (ENGINE_DUMP man=0).
function can_build(g, p, action, x, y, n)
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
      g.log(string.format("%s_POS +%d (%d,%d) arm=%d sh=%d", TAG, rt, m0.mx, m0.my, m0.armour, m0.shells))
    end
  end
  local gp = g.pill(GOAL_PILL + 1)
  local parm = gp and (gp.in_tank and -1 or gp.armour) or -2
  if parm ~= A.parm then
    A.parm = parm
    g.log(string.format("%s_PILL0 t=%d (+%d) armour=%d", TAG, tick, rt, parm))
    if parm == 0 and not A.kill then A.kill = tick end
  end
  local w1, w2 = g.wall_shots(140, 131), g.wall_shots(140, 132)
  if A.w1 == nil then A.w1, A.w2 = w1, w2 end
  if not A.wallhit and (w1 ~= A.w1 or w2 ~= A.w2) then
    A.wallhit = tick
    g.log(string.format("%s_WALL_HIT t=%d (+%d) (140,131)=%d->%d (140,132)=%d->%d", TAG, tick, rt,
      A.w1, w1, A.w2, w2))
  end
  local done = rt >= RUN_END or (A.pick and tick - A.pick >= 100) or (A.died and tick - A.died >= 100)
  if done then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("kill=%s pick=%s died=%s hits=%d dmg=%d", rel(A.kill), rel(A.pick),
    rel(A.died), A.hits, A.dmg)
  g.log(string.format("%s_END t=%d (+%s)", TAG, g.tick(), rel(g.tick())))
  g.log(TAG .. "_RESULT " .. s)
  s = s .. " wallhit=" .. rel(A.wallhit)
  local wall_first = A.wallhit and (not A.kill or A.wallhit < A.kill)
  if WANT == "fix" then
    if not A.kill then return false, "pill #0 lived; " .. s end
    if A.died and A.died < A.kill then return false, "p0 died first; " .. s end
    if wall_first then return false, "a shell hit the wall first; " .. s end
    return true, s
  end
  if not wall_first then return false, "no shell hit the wall first (bug not shown); " .. s end
  return true, s
end
