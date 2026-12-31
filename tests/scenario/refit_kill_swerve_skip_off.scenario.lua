-- refit_kill_swerve_skip_off -- SWERVE_KILL_SKIP off (the old rule): expected to fail, p0
--   swerves 50 brain ticks after the kill with no shell coming.
-- REFIT pair refit_kill_swerve_skip_off / refit_kill_swerve_skip (2026-12-18).
--
-- Andrew, Dec 18 2026, on hvm20 r01_g29_oil p0 (HELM) brain 30368: "we
-- should refit this and have a hard 'NO SWERVE' if no shots or just <= 2
-- shots are even coming its way, it should have gone right to capture_pill
-- and killed the rebuild attempt."
--
-- THE CASE, g29 p0 (HELM). p0 on (122,116) charges MAST pill #14 (117,121)
-- with its ally p1 on (119,114). #14 fires at p1, not at p0. At brain
-- 30368 #14 dies: SWERVE_ENTER mode=kill sub=charge tid=14. No shell is
-- coming at p0, so the swerve never arms; it ends at brain 30418
-- (SWERVE_TIMEOUT, never armed in 50t). Meanwhile MAST p2's builder walks
-- from (116,126) to (117,122) to rebuild #14 (CAPTURE_LGM_HUNT at 30419).
--
-- THE MAP, maps/refit_kill_swerve_skip_off.map (the pair's maps are the same file), is g29's
-- whole field at engine 57700 (brain 28850, about 30 s before the kill)
-- from the brain recording (debug series 20261218_074756_1 part 6, DH Oil
-- Rig Corners, seed 12149129, HELM p0-1 vs MAST p2-3). Its terrain
-- midpoint is (126,126), so the squares here are the game's.
--
-- THE STATE (engine 57700): every pill's square, owner and armour; every
-- base's owner and stock; pill #11 in p2's tank. #14 has armour 12 (its
-- g29 armour at that tick). No pill anger or health is set by the script
-- after the start.
--
-- THE STAGING (each one is needed and named here):
--   * p0 (HELM GoalHunter, fresh brain) starts on (125,116), its g29
--     square at engine 60000, with its g29 stocks there (armour 40,
--     shells 37, trees 18). It picks its own goal: no forced goal
--     (TEST_FORCE_GOAL would hand the dead pill to capture_pill on the next
--     think and hide the swerve).
--   * p1 (ours), p2 and p3 run the idle brain, never fire, are put back on
--     their square every tick and cannot die. p1 stands on (118,115), next
--     to its g29 blitz square (119,114). The pill fires at the nearest tank.
--     In g29 p1 stood off-centre on (119,114), 1775 WU from #14, and p0
--     1777 WU, so #14 fired at p1. A teleport puts a tank on a square's
--     centre: (119,114) is 1864 WU from #14, farther than p0 on its charge
--     square (123,117), so #14 fired at p0 (tried: p0 was hit and swerved).
--     (118,115) is 1557 WU from #14, so #14 fires at p1 as in g29.
--     p2 stands on its g29 square (115,130); p3 on (125,140).
--   * p2's builder: once #14 is down to BUILDER_AT armour (or dead), and
--     the builder is in p2's tank, the script orders it to the pill
--     (builder_order "pill"): the engine repairs a live pill or rebuilds a
--     dead one, as the MAST builder tried in g29. p2 has 40 trees.
--   * off only: cfg SWERVE_KILL_SKIP=false (the knob of the fix).
--
-- PASS (script verdict), within RUN_END engine ticks of the start: #14
-- dies (p0 kills it), and then p0 picks #14 up or p2's builder dies before
-- #14 is rebuilt. And (gate print2) p0 logs SWERVE_SKIP mode=kill with
-- handoff=true, and never SWERVE_ENTER mode=kill on #14.
--   refit_kill_swerve_skip_off (SWERVE_KILL_SKIP=false, the old rule) is
--   expected to fail: p0 enters the kill swerve on #14 and swerves 50
--   brain ticks with no shell coming (SWERVE_TIMEOUT).
--   refit_kill_swerve_skip (HELM defaults) must pass.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=5000 bots=0 ai=yesfull gametype=open seed=12149129
-- GATE: expect=fail SWERVE_KILL_SKIP=false (the old rule): p0 enters the kill swerve on #14
-- GATE: print2=SWERVE_SKIP\st=\d+\ssite=\w+\smode=kill\sshells=\d+\smax=2\stid=14\s->\scapture
-- GATE: print2_not=SWERVE_ENTER\st=\d+\smode=kill\ssub=\w+\stid=14

local TOKENS = "cfg=SWERVE_KILL_SKIP=false"
local TAG    = "KSS"

local RUN_END    = 4000       -- engine ticks after the start
local TARGET     = 14              -- g29 pill #
local BUILDER_AT = 3    -- #14 armour at or below which p2's builder is sent
local FOE        = 2               -- the seat whose builder rebuilds #14

-- g29 engine 57700. Index = g29 pill #. o = owner seat, 255 = neutral.
-- c = the seat carrying it.
local PILLS = {
  [0] = { x = 131, y = 133, o = 0, a = 12 },
  [1] = { x = 116, y = 119, o = 1, a = 14 },
  [2] = { x = 138, y = 116, o = 0, a = 6 },
  [3] = { x = 137, y = 136, o = 0, a = 15 },
  [4] = { x = 145, y = 122, o = 2, a = 15 },
  [5] = { x = 139, y = 126, o = 2, a = 11 },
  [6] = { x = 107, y = 123, o = 3, a = 15 },
  [7] = { x = 113, y = 127, o = 3, a = 14 },
  [8] = { x = 123, y = 127, o = 2, a = 15 },
  [9] = { x = 130, y = 141, o = 3, a = 15 },
  [10] = { x = 140, y = 132, o = 0, a = 15 },
  [11] = { x = 128, y = 121, o = 2, a = 0, c = 2 },
  [12] = { x = 138, y = 125, o = 0, a = 15 },
  [13] = { x = 109, y = 117, o = 1, a = 15 },
  [14] = { x = 117, y = 121, o = 3, a = 12 },
  [15] = { x = 131, y = 131, o = 3, a = 14 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 1, 90, 90, 90 },
  [1] = { 3, 60, 61, 90 },
  [2] = { 2, 90, 76, 90 },
  [3] = { 2, 59, 90, 90 },
  [4] = { 2, 90, 90, 90 },
  [5] = { 0, 90, 90, 90 },
  [6] = { 0, 24, 65, 90 },
  [7] = { 1, 90, 90, 90 },
  [8] = { 3, 90, 90, 90 },
  [9] = { 3, 90, 52, 86 },
  [10] = { 1, 90, 90, 90 },
  [11] = { 1, 31, 4, 36 },
  [12] = { 1, 27, 16, 24 },
  [13] = { 0, 90, 90, 90 },
  [14] = { 0, 82, 45, 90 },
  [15] = { 1, 84, 90, 90 },
}
local TANKS = {
  [0] = { x = 125, y = 116, dir = 4, team = 1 },
  [1] = { x = 118, y = 115, dir = 136, team = 1 },
  [2] = { x = 115, y = 130, dir = 199, team = 2 },
  [3] = { x = 125, y = 140, dir = 31, team = 2 },
}
local STOCKS0 = { armour = 40, shells = 37, mines = 0, trees = 18 }

local frame, phase, spawned = 0, "setup", {}
local A = { start = nil, pos = nil, kill = nil, got = nil, rebuilt = nil, lgm_dead = nil,
            died = nil, orders = 0, arm = nil, bstate = nil, sh = nil, shots = 0 }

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

-- p0's builder works, and p2's (the rebuild); the others get no order.
function can_build(g, p, action, x, y, n)
  if p == 0 or p == FOE then return nil end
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
  g.log(string.format("%s_PICKUP t=%d (+%s) #%d by p%d", TAG, g.tick(), rel(g.tick()), n - 1, p))
  if n - 1 == TARGET and p == 0 and not A.got then A.got = g.tick() end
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

local HELD = { 1, 2, 3 }

function on_tick(g, tick)
  frame = frame + 1
  for _, p in ipairs(HELD) do
    if not spawned[p] and frame >= 2 * p then
      spawned[p] = true
      g.spawn_bot{ slot = p, name = "held p" .. p, brain = "idle", team = TANKS[p].team, start = (p % 4) + 1 }
    end
  end
  -- the teams as in g29 (HELM p0-1, MAST p2-3)
  if frame <= 400 then
    for p = 0, 3 do if spawned[p] or (p == 0 and g.tank(0)) then g.set_team(p, TANKS[p].team) end end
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
    for _, p in ipairs(HELD) do g.set_stocks(p, { shells = 0 }) end
    g.set_stocks(FOE, { shells = 0, trees = 40 })
    A.start = g.tick()
    A.sh = STOCKS0.shells
    g.log(string.format("%s_START t=%d p0=(%d,%d) arm=%d sh=%d tr=%d allied01=%s allied02=%s tokens=%s", TAG,
      A.start, s.x, s.y, STOCKS0.armour, STOCKS0.shells, STOCKS0.trees, tostring(g.allied(0, 1)),
      tostring(g.allied(0, 2)), TOKENS))
    for i = 0, 15 do
      local q = g.pill(i + 1)
      g.log(string.format("%s_PILL0 #%d %s", TAG, i, q and string.format("(%s,%s) owner=%s armour=%s in_tank=%s",
        tostring(q.x), tostring(q.y), tostring(q.owner), tostring(q.armour), tostring(q.in_tank)) or "nil"))
    end
    phase = "run"
    return
  end
  if phase ~= "run" then return end
  local rt = tick - A.start
  if not m0.dead then
    local key = m0.mx * 256 + m0.my
    if key ~= A.pos then
      A.pos = key
      g.log(string.format("%s_POS +%d p0=(%d,%d) arm=%d sh=%d", TAG, rt, m0.mx, m0.my, m0.armour, m0.shells))
    end
    if m0.shells < (A.sh or m0.shells) then
      A.shots = A.shots + 1
      g.log(string.format("%s_P0_SHOT t=%d (+%d) at=(%d,%d) dir=%s", TAG, tick, rt, m0.mx, m0.my, tostring(m0.dir)))
    end
    A.sh = m0.shells
  end
  -- #14: armour changes, the kill and a rebuild.
  local p = g.pill(TARGET + 1)
  local a = p and (p.in_tank and -1 or p.armour) or -2
  if a ~= A.arm then
    g.log(string.format("%s_PILL t=%d (+%d) #%d armour=%d owner=%s", TAG, tick, rt, TARGET, a,
      tostring(p and p.owner)))
    if a == 0 and not A.kill then
      A.kill = tick
      g.log(string.format("%s_KILL t=%d (+%d) #%d dead, p0=(%d,%d)", TAG, tick, rt, TARGET, m0.mx, m0.my))
    elseif A.kill and not A.got and a > 0 and not A.rebuilt then
      A.rebuilt = tick
      g.log(string.format("%s_REBUILT t=%d (+%d) #%d armour=%d owner=%s (%d ticks after the kill)", TAG, tick, rt,
        TARGET, a, tostring(p and p.owner), tick - A.kill))
    end
    A.arm = a
  end
  -- p2's builder: out to #14 once it is low (or dead).
  local b = g.builder(FOE)
  local bs = b and b.state or "nil"
  if bs ~= A.bstate then
    g.log(string.format("%s_LGM t=%d (+%d) p%d builder %s at=(%s,%s)", TAG, tick, rt, FOE, bs,
      tostring(b and b.mx), tostring(b and b.my)))
    if A.kill and not A.lgm_dead and (bs == "dead" or bs == "parachuting") then
      A.lgm_dead = tick
      g.log(string.format("%s_LGM_KILLED t=%d (+%d) (%d ticks after the kill)", TAG, tick, rt, tick - A.kill))
    end
    A.bstate = bs
  end
  if bs == "in_tank" and a >= 0 and a <= BUILDER_AT and not A.got and A.orders < 6 then
    A.orders = A.orders + 1
    local ok, e = g.builder_order(FOE, "pill", PILLS[TARGET].x, PILLS[TARGET].y)
    g.log(string.format("%s_LGM_ORDER t=%d (+%d) #%d armour=%d ok=%s %s", TAG, tick, rt, TARGET, a,
      tostring(ok), tostring(e or "")))
  end
  local done = rt >= RUN_END or (A.died and tick - A.died >= 200)
               or (A.got and tick - A.got >= 300) or (A.rebuilt and tick - A.rebuilt >= 300)
  if done then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("kill=%s got=%s lgm_killed=%s rebuilt=%s died=%s shots=%d orders=%d",
    rel(A.kill), rel(A.got), rel(A.lgm_dead), rel(A.rebuilt), rel(A.died), A.shots, A.orders)
  g.log(string.format("%s_END t=%d (+%s)", TAG, g.tick(), rel(g.tick())))
  g.log(TAG .. "_RESULT " .. s)
  if not A.kill then return false, "p0 never killed #14; " .. s end
  local first = A.got
  if A.lgm_dead and (not first or A.lgm_dead < first) then first = A.lgm_dead end
  if not first then return false, "p0 neither picked #14 up nor killed the builder; " .. s end
  if A.rebuilt and A.rebuilt < first then return false, "#14 was rebuilt first; " .. s end
  return true, s
end
