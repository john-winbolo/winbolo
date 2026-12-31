-- refit_blitzask_off -- the old call rules
-- The Dream Soda IV map of refit_blitzwait_g3 with every tank moved up to two
-- squares. Seven bots, two team attack calls (pill #5 and pill #13; log #4 and
-- #12). The team never attacked, and three bots stood still for 14 to 18 s:
--   * bots that had asked to join counted each other as crew, all read
--     "full", withdrew and asked again, about 25 times a second;
--   * a bot answered only the nearest call, and said "busy" to it although
--     its own goal was the pill of the other call;
--   * a leader left his own call, with bots asking to join, to help another.
-- C.BLITZ_ASKERS_NOT_CREW, C.BLITZ_ANSWER_GOAL_CALL, C.BLITZ_SWITCH_KEEPS_CREW.
-- _off: the three knobs are off, and PASS means the bug is still reproduced.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=4000 bots=0 ai=yesfull gametype=open seed=2 

local TOKENS  = "cfg=BLITZ_ASKERS_NOT_CREW=false;cfg=BLITZ_ANSWER_GOAL_CALL=false;cfg=BLITZ_SWITCH_KEEPS_CREW=false"
local WANT    = "bug"      -- "bug" or "fix"
local TAG     = "BASK"
local RUN_END = 2400       -- engine ticks after the start

-- Index = the bot log's pill # (the viewer's number is one more). o = owner
-- seat, 255 = neutral. c = the seat that carries it.
local PILLS = {
  [0] = { x = 118, y = 126, o = 6, a = 15 },
  [1] = { x = 129, y = 126, o = 13, a = 13 },
  [2] = { x = 127, y = 125, o = 13, a = 0, c = 13 },
  [3] = { x = 126, y = 125, o = 13, a = 0, c = 13 },
  [4] = { x = 134, y = 114, o = 13, a = 15 },
  [5] = { x = 125, y = 131, o = 13, a = 15 },
  [6] = { x = 125, y = 132, o = 13, a = 0, c = 13 },
  [7] = { x = 124, y = 147, o = 1, a = 15 },
  [8] = { x = 133, y = 125, o = 13, a = 15 },
  [9] = { x = 130, y = 134, o = 13, a = 6 },
  [10] = { x = 117, y = 136, o = 7, a = 15 },
  [11] = { x = 125, y = 126, o = 13, a = 0, c = 13 },
  [12] = { x = 129, y = 122, o = 13, a = 15 },
  [13] = { x = 131, y = 132, o = 13, a = 15 },
  [14] = { x = 130, y = 143, o = 13, a = 15 },
  [15] = { x = 125, y = 133, o = 13, a = 15 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 7, 90, 90, 90 },
  [1] = { 7, 78, 11, 90 },
  [2] = { 11, 10, 10, 10 },
  [3] = { 13, 62, 79, 90 },
  [4] = { 13, 90, 78, 90 },
  [5] = { 13, 90, 90, 90 },
  [6] = { 1, 64, 90, 90 },
  [7] = { 13, 35, 90, 90 },
  [8] = { 13, 49, 51, 85 },
  [9] = { 13, 90, 90, 90 },
  [10] = { 6, 90, 56, 90 },
  [11] = { 11, 90, 1, 90 },
  [12] = { 1, 90, 90, 90 },
  [13] = { 13, 64, 68, 90 },
  [14] = { 13, 90, 66, 90 },
  [15] = { 13, 90, 90, 90 },
}
local REAL  = { [1] = true, [6] = true, [7] = true, [8] = true, [9] = true, [10] = true, [11] = true }   -- seats that run the real brain
local TANKS = {   -- stocks only for the seats in REAL
  [1] = { x = 118, y = 119, dir = 6, team = 2, armour = 40, shells = 28, mines = 0, trees = 10 },
  [6] = { x = 121, y = 118, dir = 205, team = 2, armour = 40, shells = 33, mines = 0, trees = 13 },
  [7] = { x = 120, y = 125, dir = 122, team = 2, armour = 40, shells = 34, mines = 7, trees = 15 },
  [8] = { x = 108, y = 115, dir = 164, team = 2, armour = 40, shells = 33, mines = 0, trees = 20 },
  [9] = { x = 119, y = 117, dir = 121, team = 2, armour = 40, shells = 30, mines = 8, trees = 12 },
  [10] = { x = 118, y = 114, dir = 28, team = 2, armour = 40, shells = 29, mines = 0, trees = 8 },
  [11] = { x = 122, y = 115, dir = 187, team = 2, armour = 40, shells = 24, mines = 2, trees = 4 },
  [13] = { x = 144, y = 134, dir = 222, team = 1 },
}

local MORTAL = {}   -- held seats the case lets die
local frame, phase, spawned = 0, "setup", {}
local A = { start = nil, pos = {}, died = {}, still = {}, best = {} }
local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

function on_choose_start(g, p) return (p % 10) + 1 end

function can_die(g, kind, n, killer, cause, pill)
  if kind ~= "tank" and kind ~= "builder" then return nil end
  if phase ~= "run" or not (REAL[n] or MORTAL[n]) then return false end
  return nil
end

function can_build(g, p, action, x, y, n)
  if REAL[p] then return nil end
  return false
end

function on_tank_killed(g, p, killer, cause, scripted)
  if phase ~= "run" then return end
  A.died[p] = A.died[p] or g.tick()
  if MORTAL[p] then TANKS[p] = nil end   -- dead: no longer held in place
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

local NAMES = { [1] = "HELM p1", [6] = "HELM p6", [7] = "HELM p7", [8] = "HELM p8", [9] = "HELM p9", [10] = "HELM p10", [11] = "HELM p11" }
local PILL, CALLER = 4, 10
-- A bot that stands on one square this long (engine ticks) waits for nothing.
local LONG = 1500
local function pill_arm(g) local p = g.pill(PILL + 1); return p and p.armour or -1 end
function case_start(g)
  -- p10 called the team attack in the game; the others join by themselves.
  local ok, e = g.hint(CALLER, { verb = "attack", pill = PILL + 1 })
  if not ok then g.log(TAG .. " hint refused: " .. tostring(e)) end
end
local function stood()
  local n = 0
  for p = 1, 11 do if REAL[p] and (A.best[p] or 0) >= LONG then n = n + 1 end end
  return n
end
local function report(g)
  local s = {}
  for p = 1, 11 do if REAL[p] then s[#s + 1] = "p" .. p .. "=" .. (A.best[p] or 0) end end
  return string.format("stood=%d pill5_armour=%d taken=%s longest_still: %s", stood(), pill_arm(g),
    rel(A.pick and A.pick[PILL] and A.pick[PILL].t), table.concat(s, " "))
end
function case_tick(g, tick, rt) return nil end
function case_end(g)
  g.log(TAG .. "_RESULT " .. report(g))
  if WANT == "bug" then
    if stood() < 3 then return false, "bug not reproduced; " .. report(g) end
    return true, "bug reproduced: the bots stood and waited; " .. report(g)
  end
  if stood() > 0 then return false, "bots stood and waited; " .. report(g) end
  if pill_arm(g) > 0 and not (A.pick and A.pick[PILL]) then return false, "the pill was not killed; " .. report(g) end
  return true, "no bot stood for long, the pill was killed; " .. report(g)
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
