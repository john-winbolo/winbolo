-- refit_blitzjoin_ibis_off -- the old order of checks
-- Dream Soda IV (2026-12-29) round 2, 1:14: Ibis (p6) stood still next to
-- neutral pill #14. Real map, pills, bases, positions and stocks. p1 calls a
-- team attack on the pill. p6 (5 armour) joins it. The team count was read
-- before the goal was marked as a team attack, so the solo rule (20 armour for
-- a pill at 13+) dropped the goal in the same think, and p6 joined again.
-- C.BLITZ_COUNT_ON_COMMIT counts again when the goal becomes a team attack.
-- _off: the knob is off, and PASS means the bug is still reproduced.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=4000 bots=0 ai=yesfull gametype=open seed=2 print2=BLITZ_ACCEPT_DROP.*armour_too_low

local TOKENS  = "cfg=BLITZ_COUNT_ON_COMMIT=false"
local WANT    = "bug"      -- "bug" or "fix"
local TAG     = "IBIS"
local RUN_END = 1500       -- engine ticks after the start

-- Index = the bot log's pill # (the viewer's number is one more). o = owner
-- seat, 255 = neutral. c = the seat that carries it.
local PILLS = {
  [0] = { x = 106, y = 127, o = 12, a = 0, c = 12 },
  [1] = { x = 116, y = 123, o = 12, a = 11 },
  [2] = { x = 128, y = 123, o = 3, a = 0 },
  [3] = { x = 128, y = 124, o = 255, a = 6 },
  [4] = { x = 130, y = 114, o = 3, a = 15 },
  [5] = { x = 150, y = 127, o = 255, a = 0 },
  [6] = { x = 116, y = 128, o = 12, a = 0, c = 12 },
  [7] = { x = 117, y = 128, o = 12, a = 0, c = 12 },
  [8] = { x = 139, y = 128, o = 255, a = 15 },
  [9] = { x = 140, y = 128, o = 255, a = 14 },
  [10] = { x = 106, y = 129, o = 12, a = 0, c = 12 },
  [11] = { x = 116, y = 139, o = 1, a = 15 },
  [12] = { x = 128, y = 132, o = 255, a = 15 },
  [13] = { x = 128, y = 142, o = 255, a = 15 },
  [14] = { x = 148, y = 141, o = 3, a = 8 },
  [15] = { x = 150, y = 129, o = 255, a = 0 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 12, 68, 88, 90 },
  [1] = { 12, 77, 89, 90 },
  [2] = { 12, 72, 88, 90 },
  [3] = { 3, 90, 85, 90 },
  [4] = { 3, 90, 73, 90 },
  [5] = { 3, 59, 90, 90 },
  [6] = { 12, 85, 90, 90 },
  [7] = { 3, 90, 90, 90 },
  [8] = { 3, 90, 90, 90 },
  [9] = { 3, 90, 90, 90 },
  [10] = { 6, 61, 33, 90 },
  [11] = { 12, 72, 45, 90 },
  [12] = { 1, 84, 79, 90 },
  [13] = { 3, 90, 90, 90 },
  [14] = { 3, 74, 60, 90 },
  [15] = { 3, 90, 68, 90 },
}
local REAL  = { [1] = true, [6] = true }   -- seats that run the real brain
local TANKS = {   -- stocks only for the seats in REAL
  [1] = { x = 118, y = 135, dir = 110, team = 2, armour = 40, shells = 31, mines = 0, trees = 15 },
  [3] = { x = 148, y = 140, dir = 122, team = 1 },
  [6] = { x = 136, y = 145, dir = 227, team = 2, armour = 5, shells = 9, mines = 3, trees = 20 },
  [12] = { x = 108, y = 139, dir = 161, team = 2 },
}

local frame, phase, spawned = 0, "setup", {}
local A = { start = nil, pos = {}, died = {}, still = {}, best = {} }
local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

function on_choose_start(g, p) return (p % 10) + 1 end

function can_die(g, kind, n, killer, cause, pill)
  if kind ~= "tank" and kind ~= "builder" then return nil end
  if phase ~= "run" or not REAL[n] then return false end
  return nil
end

function can_build(g, p, action, x, y, n)
  if REAL[p] then return nil end
  return false
end

function on_tank_killed(g, p, killer, cause, scripted)
  if phase ~= "run" then return end
  A.died[p] = A.died[p] or g.tick()
  g.log(string.format("%s_TANK_DIED +%s p%d killer=%s cause=%s", TAG, rel(g.tick()), p, tostring(killer), tostring(cause)))
end

function on_pill_placed(g, n, p, armour, scripted)
  if phase ~= "run" or scripted then return end
  local pl = g.pill(n)
  g.log(string.format("%s_PLACED +%s #%d by p%d at=(%s,%s)", TAG, rel(g.tick()), n - 1, p, tostring(pl and pl.x), tostring(pl and pl.y)))
end

function on_pill_picked_up(g, n, p, scripted)
  if scripted or phase ~= "run" then return end
  A.pick = A.pick or {}; A.pick[n - 1] = A.pick[n - 1] or { t = g.tick(), p = p }
  g.log(string.format("%s_PICKUP +%s #%d by p%d", TAG, rel(g.tick()), n - 1, p))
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

local NAMES = { [1] = "HELM p1", [6] = "HELM p6" }
local IBIS, PILL = 6, 13
local function pill_arm(g) local p = g.pill(PILL + 1); return p and p.armour or -1 end
function case_start(g)
  -- p1 calls the team attack on this pill, as in the game.
  local ok, e = g.hint(1, { verb = "attack", pill = PILL + 1 })
  if not ok then g.log(TAG .. " hint refused: " .. tostring(e)) end
end
local function report(g)
  return string.format("p6_still=%d p6_died=%s pill14_armour=%d taken=%s", A.best[IBIS] or 0,
    rel(A.died[IBIS]), pill_arm(g), rel(A.pick and A.pick[PILL] and A.pick[PILL].t))
end
function case_tick(g, tick, rt) return nil end
function case_end(g)
  g.log(TAG .. "_RESULT " .. report(g))
  local hurt = pill_arm(g) < PILLS[PILL].a or (A.pick and A.pick[PILL]) ~= nil
  if WANT == "bug" then
    if hurt then return false, "bug not reproduced: the pill was shot; " .. report(g) end
    return true, "bug reproduced: the pill was never shot; " .. report(g)
  end
  if not hurt then return false, "the team attack never shot the pill; " .. report(g) end
  return true, "the team attack went on; " .. report(g)
end


function on_tick(g, tick)
  frame = frame + 1
  if phase == "setup" then
    for p = 0, 13 do
      if TANKS[p] and not REAL[p] and not spawned[p] and frame >= 2 + 2 * p then
        spawned[p] = true
        local u, err = g.spawn_bot{ slot = p, name = "held p" .. p, brain = "idle", team = TANKS[p].team, start = (p % 10) + 1 }
        if u == nil then g.log(TAG .. " spawn_bot(held) failed: " .. tostring(err)) end
      end
    end
    if frame >= 20 then for p = 0, 13 do if TANKS[p] and not REAL[p] then hold(g, p) end end end
    if frame == 40 then
      for p = 0, 13 do if REAL[p] then
        local u, err = g.spawn_bot{ slot = p, name = NAMES[p] or ("HELM p" .. p), team = TANKS[p].team, start = (p % 10) + 1,
                                    init = g.init_tokens(TOKENS) }
        if u == nil then g.log(TAG .. " spawn_bot failed: " .. tostring(err)) end
      end end
      phase = "wait"
    end
    return
  end
  for p = 0, 13 do if TANKS[p] and not REAL[p] then hold(g, p) end end
  if phase == "wait" then
    for p = 0, 13 do if TANKS[p] and not g.tank(p) then return end end
    set_world(g)
    for p = 0, 13 do if REAL[p] then
      local s = TANKS[p]
      g.teleport(p, s.x, s.y, s.dir); g.set_speed(p, 0); g.set_stocks(p, s)
    end end
    A.start = g.tick()
    g.log(string.format("%s_START t=%d want=%s tokens=%s", TAG, A.start, WANT, TOKENS))
    phase = "run"
    if case_start then case_start(g) end
    return
  end
  if phase ~= "run" then return end
  local rt = tick - A.start
  for p = 0, 13 do if REAL[p] then
    local t = g.tank(p)
    if t and not t.dead then
      local key = t.mx * 256 + t.my
      if key ~= A.pos[p] then
        A.pos[p] = key; A.still[p] = tick
        g.log(string.format("%s_POS +%d p%d=(%d,%d) arm=%d sh=%d", TAG, rt, p, t.mx, t.my, t.armour, t.shells))
      end
      local d = tick - (A.still[p] or tick)
      if d > (A.best[p] or 0) then A.best[p] = d end
    end
  end end
  local ok, why = case_tick(g, tick, rt)
  if ok == nil and rt >= RUN_END then ok, why = case_end(g) end
  if ok ~= nil then phase = "done"; verdict(ok, why) end
end
