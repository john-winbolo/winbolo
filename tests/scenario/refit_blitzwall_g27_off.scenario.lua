-- refit_blitzwall_g27_off -- BLITZ_PILL_BLOCKER_ONLY off (the old rule): expected to fail;
--   the soldier of a two-tank blitz still builds a wall shield.
-- REFIT pair refit_blitzwall_g27_off / refit_blitzwall_g27_on (2026-12-19).
--
-- Andrew, Dec 19 2026, on hvm22 r01_g27_oil part 1: in a blitz (2+ tanks)
-- only the commander (captain) builds wall blockers. The soldiers build
-- no walls; they take part only in the one blocker pill of the blitz.
--
-- THE CASE, g27 (oil map, HELM p0-1 vs MAST p2-3). Pill #1 (113,124) is
-- neutral, armour 15. p0 (commander) committed to #1 at brain 1748 with
-- nobody free to join and built a wall shield: (113,120), (113,119) and
-- (113,118). That is allowed. p1 accepted the blitz at brain 2166, was
-- moved off p0's spot (brj), and at its new spot (brain 2518) ALSO built a
-- wall shield: (113,123), (113,122) and (112,119). That is the bug: its
-- in-position test counts the soldiers that joined IT (always 0 for a
-- soldier), so it took itself for a lone commander.
--
-- THE MAP, maps/refit_blitzwall_g27_off.map (the pair's maps are the same
-- file), is g27's whole field at engine 3418 (brain 1709) from the series'
-- brainrec.btr (debug series 20261219_072551_1_hvm22_r01_g27_oil_LOSS).
--
-- THE STATE (engine 3418, brain 1709): every pill (all neutral) and every
-- base's owner and stock. p0 (HELM GoalHunter, fresh brain) starts on its
-- refuel base (109,115), armour 40, shells 24, trees 16, as in g27.
-- p1 (HELM GoalHunter, fresh brain) starts on (113,112), armour 40, shells 0,
-- trees 0, and is held there for P1_HOLD engine ticks. In g27 p1 had just
-- respawned at sea on (110,112) and was on (113,112) at brain 1850, on its
-- way to refuel on base (115,109). The hold stands for that drive, so p1
-- reaches the base and joins the blitz near the same moment as in g27
-- (while p0 builds its third wall).
--
-- THE OTHER TANKS p2 and p3 (MAST side) run the idle brain on their g27
-- squares, never fire, are put back on their square every tick and cannot
-- die. Their builders are refused every order.
--
-- Andrew, Dec 19 (relayed): "only the captain should be building wall
-- blockers". p0's three walls (the commander) are fine; p1's are the bug.
--
-- PASS (the gate log checks; the script verdict only reports):
--   both: a blitz forms (p1 logs BLITZ_ACCEPTED for pill #1).
--   fix (refit_blitzwall_g27_on): the soldier (the bot that accepted)
--     sends its builder to no wall-shield wall near pill #1 (within 8
--     squares, Manhattan) after its accept, and logs pill_blocker_only.
--   bug (refit_blitzwall_g27_off, expect=fail): it does (g27: (113,123),
--     (113,122), (112,119)).
--   fix 2 (Andrew, Dec 19, on the first FIXED video): at the blitz GO,
--     p0 stands on its fire line a little in front of its approach point.
--     The fast setup plan fails there (leeway), and its undo used to drive
--     p0 back to the approach point. With PT2_FAST_SETUP_UNDO_ON_LINE the
--     tank goes on from where it stands: no PT2_FAST_SETUP_UNDO on #1.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=4000 bots=0 ai=yesfull gametype=open
-- GATE: expect=fail BLITZ_PILL_BLOCKER_ONLY=false (the old rule): the blitz soldier builds a wall shield on #1
-- GATE: log expect /BLITZ_ACCEPTED t=\d+ by C\d/
-- GATE: log forbid /BUILDER_WALL_DISPATCH t=\d+ mode=wall_shield action=\w+ wall=\((?P<wx>\d+),(?P<wy>\d+)\)/
-- GATE: + withbot /BLITZ_ACCEPTED t=\d+ by C\d+ pill=1\s*$/ where tick > jtick and mdist(wx, wy, 113, 124) <= 8
-- GATE: log forbid /PT2_FAST_SETUP_UNDO t=\d+ pill=\(113,124\)/

local TOKENS = "cfg=BLITZ_PILL_BLOCKER_ONLY=false;cfg=PT2_FAST_SETUP_UNDO_ON_LINE=false"
local WANT   = "bug"          -- "bug" or "fix" (reported only; the GATE log checks judge)
local TAG    = "BLITZWALL"

local RUN_END = 3000          -- engine ticks after the start (30 s)
local P1_HOLD = 240           -- engine ticks p1 is held on (113,112) (g27 brain 1709-1850)
local GOAL_PILL = 1           -- g27 pill #1 (113,124), neutral

-- g27 engine 3418. Index = g27 pill #. o = owner seat, 255 = neutral.
local PILLS = {
  [0] = { x = 124, y = 113, o = 255, a = 14 },
  [1] = { x = 113, y = 124, o = 255, a = 15 },
  [2] = { x = 128, y = 113, o = 255, a = 15 },
  [3] = { x = 139, y = 124, o = 255, a = 15 },
  [4] = { x = 124, y = 139, o = 255, a = 14 },
  [5] = { x = 139, y = 128, o = 255, a = 14 },
  [6] = { x = 128, y = 139, o = 255, a = 15 },
  [7] = { x = 113, y = 128, o = 255, a = 15 },
  [8] = { x = 123, y = 130, o = 255, a = 15 },
  [9] = { x = 122, y = 130, o = 255, a = 15 },
  [10] = { x = 123, y = 122, o = 255, a = 15 },
  [11] = { x = 122, y = 122, o = 255, a = 15 },
  [12] = { x = 129, y = 122, o = 255, a = 15 },
  [13] = { x = 130, y = 122, o = 255, a = 15 },
  [14] = { x = 129, y = 130, o = 255, a = 15 },
  [15] = { x = 130, y = 130, o = 255, a = 15 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 1, 90, 90, 90 },
  [1] = { 3, 90, 90, 90 },
  [2] = { 2, 90, 90, 90 },
  [3] = { 2, 90, 90, 90 },
  [4] = { 2, 90, 90, 90 },
  [5] = { 0, 90, 90, 90 },
  [6] = { 0, 90, 90, 90 },
  [7] = { 0, 90, 90, 90 },
  [8] = { 3, 90, 90, 90 },
  [9] = { 3, 65, 90, 90 },
  [10] = { 1, 90, 66, 90 },
  [11] = { 2, 90, 62, 90 },
  [12] = { 2, 90, 90, 90 },
  [13] = { 0, 90, 90, 90 },
  [14] = { 0, 90, 90, 90 },
  [15] = { 1, 90, 90, 90 },
}
local TANKS = {
  [0] = { x = 109, y = 115, dir = 156, team = 1 },
  [1] = { x = 113, y = 112, dir = 35, team = 1 },
  [2] = { x = 115, y = 143, dir = 121, team = 2 },
  [3] = { x = 137, y = 141, dir = 198, team = 2 },
}
local STOCK = {
  [0] = { armour = 40, shells = 24, mines = 0, trees = 16 },
  [1] = { armour = 40, shells = 0, mines = 0, trees = 0 },
}
local OURS, HELD = { 0, 1 }, { 2, 3 }

local frame, phase, spawned = 0, "setup", {}
local A = { start = nil, pos = {}, died = {}, walls = { [0] = {}, [1] = {} }, pills = { [0] = {}, [1] = {} },
            parm = nil, kill = nil, pick = nil }

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

function on_choose_start(g, p) return (p % 4) + 1 end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" and (n == 2 or n == 3) then return false end
  if kind == "tank" and phase ~= "run" then return false end
  return nil
end

-- Our builders work in the run; every wall and pill order is logged. The
-- held tanks' builders are refused, as are ours before the run starts.
function can_build(g, p, action, x, y, n)
  if (p == 0 or p == 1) and phase == "run" then
    local rt = g.tick() - A.start
    if action == "building" then
      A.walls[p][#A.walls[p] + 1] = string.format("(%d,%d)+%d", x, y, rt)
    elseif action == "pill" then
      A.pills[p][#A.pills[p] + 1] = string.format("(%d,%d)+%d", x, y, rt)
    end
    g.log(string.format("%s_BUILD t=%d (+%d) p%d %s (%d,%d)", TAG, g.tick(), rt, p, tostring(action), x, y))
    return nil
  end
  return false
end

function on_tank_killed(g, p, killer, cause, scripted)
  if phase ~= "run" or (p ~= 0 and p ~= 1) or A.died[p] then return end
  A.died[p] = g.tick()
  g.log(string.format("%s_TANK_DIED t=%d (+%s) p%d cause=%s", TAG, g.tick(), rel(g.tick()), p, tostring(cause)))
end

function on_pill_picked_up(g, n, p, scripted)
  if scripted or phase ~= "run" then return end
  g.log(string.format("%s_PICKUP t=%d (+%s) p%d pill #%d", TAG, g.tick(), rel(g.tick()), p, n - 1))
  if n - 1 == GOAL_PILL and not A.pick then A.pick = g.tick() end
end

local function set_world(g)
  for i = 0, 15 do
    local s, n = PILLS[i], i + 1
    g.move_pill(n, s.x, s.y)
    local ok, e
    if s.o == 255 then ok, e = g.set_pill_owner(n) else ok, e = g.set_pill_owner(n, s.o) end
    if not ok then g.log(TAG .. " set_pill_owner #" .. i .. " refused: " .. tostring(e)) end
    g.set_pill_armour(n, s.a)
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
    if frame == 40 or frame == 42 then
      local p = (frame == 40) and 0 or 1
      spawned[p] = true
      local u, err = g.spawn_bot{ slot = p, name = "HELM p" .. p, team = 1, start = p + 1,
                                  init = g.init_tokens(TOKENS) }
      if u == nil then g.log(TAG .. " spawn_bot(p" .. p .. ") failed: " .. tostring(err)) end
      if p == 1 then phase = "wait_ours" end
    end
    return
  end
  for _, p in ipairs(HELD) do hold(g, p) end
  if phase == "wait_ours" then
    if not (g.tank(0) and g.tank(1)) then return end
    set_world(g)
    for _, p in ipairs(OURS) do
      local s = TANKS[p]
      g.teleport(p, s.x, s.y, s.dir); g.set_speed(p, 0); g.set_boat(p, false)
      g.set_stocks(p, STOCK[p])
    end
    A.start = g.tick()
    g.log(string.format("%s_START t=%d p0=(%d,%d) p1=(%d,%d) want=%s tokens=%s", TAG, A.start,
      TANKS[0].x, TANKS[0].y, TANKS[1].x, TANKS[1].y, WANT, TOKENS))
    phase = "run"
    return
  end
  if phase ~= "run" then return end
  local rt = tick - A.start
  if rt < P1_HOLD then hold(g, 1) elseif not A.p1_free then
    A.p1_free = tick
    g.log(string.format("%s_P1_FREE t=%d (+%d)", TAG, tick, rt))
  end
  for _, p in ipairs(OURS) do
    local m = g.tank(p)
    if m and not m.dead then
      local key = m.mx * 256 + m.my
      if key ~= A.pos[p] then
        A.pos[p] = key
        g.log(string.format("%s_POS +%d p%d (%d,%d) arm=%d sh=%d tr=%d", TAG, rt, p, m.mx, m.my, m.armour,
          m.shells, m.trees))
      end
    end
  end
  local gp = g.pill(GOAL_PILL + 1)
  local parm = gp and (gp.in_tank and -1 or gp.armour) or -2
  if parm ~= A.parm then
    A.parm = parm
    g.log(string.format("%s_PILL1 t=%d (+%d) armour=%d owner=%s", TAG, tick, rt, parm, tostring(gp and gp.owner)))
    if parm == 0 and not A.kill then A.kill = tick end
  end
  local done = rt >= RUN_END or (A.pick and tick - A.pick >= 200)
  if done then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local function list(t) return (#t > 0) and table.concat(t, ",") or "-" end
  g.log(string.format("%s_END t=%d (+%s)", TAG, g.tick(), rel(g.tick())))
  -- One short line each: a long log line is cut.
  g.log(TAG .. "_RESULT walls p0=" .. list(A.walls[0]))
  g.log(TAG .. "_RESULT walls p1=" .. list(A.walls[1]))
  g.log(string.format("%s_RESULT pills p0=%s p1=%s kill=%s pick=%s died p0=%s p1=%s", TAG, list(A.pills[0]),
    list(A.pills[1]), rel(A.kill), rel(A.pick), rel(A.died[0]), rel(A.died[1])))
  return true, "want=" .. WANT .. " (GATE log checks judge); p1 walls=" .. #A.walls[1]
end
