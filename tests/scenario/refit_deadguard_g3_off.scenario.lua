-- refit_deadguard_g3_off -- the old order of checks
-- Dream Soda IV (2026-12-29) round 2, 3:50: Magpie-Lark (p11) and Crested
-- Pigeon (p9) guarded our dead pill #7 (log #6) from 9.4 and 9.8 tiles. A tank
-- gun reaches 7, so they could not stop the enemy that drove in and took it.
-- Real map, pills, bases, positions and stocks. The enemy p13 is a held tank:
-- it waits near the pill, then drives onto it. Enemy pill #16 stands beside
-- pill #7, but squares southeast of base #7 are inside gun range and safe.
-- C.DEFEND_DEAD_GUARD_CLOSE: the guard parks inside gun range and fights the
-- tank that drives for the pill. The drive takes 1.5 s, so shots alone can not
-- save the pill here; PASS = the guard was in range and hit the tank twice.
-- _off: the knob is off, and PASS means the bug is still reproduced.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=4000 bots=0 ai=yesfull gametype=open seed=2 print2=DEFEND_STAY.*here_safe

local TOKENS  = "cfg=DEFEND_DEAD_GUARD_CLOSE=false"
local WANT    = "bug"      -- "bug" or "fix"
local TAG     = "DGRD"
local RUN_END = 1000       -- engine ticks after the start

-- Index = the bot log's pill # (the viewer's number is one more). o = owner
-- seat, 255 = neutral. c = the seat that carries it.
local PILLS = {
  [0] = { x = 120, y = 112, o = 8, a = 0, c = 8 },
  [1] = { x = 129, y = 126, o = 0, a = 14 },
  [2] = { x = 126, y = 122, o = 9, a = 15 },
  [3] = { x = 128, y = 124, o = 0, a = 0 },
  [4] = { x = 134, y = 114, o = 0, a = 13 },
  [5] = { x = 141, y = 128, o = 13, a = 0, c = 13 },
  [6] = { x = 124, y = 130, o = 8, a = 0 },
  [7] = { x = 117, y = 128, o = 8, a = 0, c = 8 },
  [8] = { x = 133, y = 125, o = 13, a = 15 },
  [9] = { x = 130, y = 134, o = 0, a = 15 },
  [10] = { x = 117, y = 136, o = 8, a = 15 },
  [11] = { x = 125, y = 126, o = 8, a = 15 },
  [12] = { x = 129, y = 122, o = 0, a = 15 },
  [13] = { x = 131, y = 132, o = 0, a = 15 },
  [14] = { x = 130, y = 143, o = 0, a = 15 },
  [15] = { x = 125, y = 133, o = 0, a = 11 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 8, 90, 90, 90 },
  [1] = { 8, 90, 30, 90 },
  [2] = { 8, 26, 81, 72 },
  [3] = { 0, 90, 83, 90 },
  [4] = { 0, 90, 90, 90 },
  [5] = { 0, 90, 90, 90 },
  [6] = { 8, 73, 90, 90 },
  [7] = { 0, 90, 90, 90 },
  [8] = { 0, 90, 90, 90 },
  [9] = { 0, 90, 90, 90 },
  [10] = { 8, 72, 84, 90 },
  [11] = { 11, 90, 24, 90 },
  [12] = { 8, 83, 90, 90 },
  [13] = { 0, 90, 68, 89 },
  [14] = { 13, 90, 75, 90 },
  [15] = { 13, 90, 90, 90 },
}
local REAL  = { [9] = true, [11] = true }   -- seats that run the real brain
local TANKS = {   -- stocks only for the seats in REAL
  [0] = { x = 142, y = 123, dir = 158, team = 1 },
  [8] = { x = 100, y = 122, dir = 131, team = 2 },
  [9] = { x = 120, y = 119, dir = 221, team = 2, armour = 35, shells = 30, mines = 8, trees = 20 },
  [11] = { x = 119, y = 122, dir = 232, team = 2, armour = 40, shells = 36, mines = 2, trees = 10 },
  [13] = { x = 130, y = 133, dir = 156, team = 1 },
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

local NAMES = { [9] = "HELM p9", [11] = "HELM p11" }
local PILL, FOE, GUARD = 6, 13, 11
-- The enemy tank waits near the dead pill, then drives onto it (one square
-- each STEP engine ticks) from GO on.
local GO, STEP = 700, 30
local PATH = { { 129, 133 }, { 128, 132 }, { 127, 132 }, { 126, 131 }, { 125, 131 }, { 124, 130 } }
-- A guard that stands this long, farther from the pill than a tank gun
-- reaches, does nothing (engine ticks).
local LONG, GUN = 400, 7.1
local D = { far = 0, cur = 0 }
function case_start(g) end
local function report(g)
  local k = A.pick and A.pick[PILL]
  return string.format("p11_stood_out_of_range=%d p13_min_armour=%s p13_died=%s pill7=%s", D.far, tostring(D.arm), rel(A.died[FOE]),
    k and ("+" .. (k.t - A.start) .. " by p" .. k.p) or "-")
end
function case_tick(g, tick, rt)
  local pl = PILLS[PILL]
  if rt == GO then MORTAL[FOE] = true end
  if rt >= GO and TANKS[FOE] then
    local s = PATH[math.min(#PATH, 1 + math.floor((rt - GO) / STEP))]
    TANKS[FOE].x, TANKS[FOE].y = s[1], s[2]
  end
  local e = g.tank(FOE)
  if e and not e.dead and (not D.arm or e.armour < D.arm) then
    D.arm = e.armour
    g.log(string.format("%s_FOE_ARMOUR +%d %d", TAG, rt, e.armour))
  end
  if not (A.pick and A.pick[PILL]) then
    local t = g.tank(GUARD)
    local key = t and not t.dead and (t.mx * 256 + t.my)
    local d = key and math.sqrt((t.mx - pl.x) ^ 2 + (t.my - pl.y) ^ 2) or 0
    if not (key and key == D.key and d > GUN) then D.t0 = tick end
    D.cur = tick - D.t0
    D.key = key
    if D.cur > D.far then D.far = D.cur end
  end
  return nil
end
function case_end(g)
  g.log(TAG .. "_RESULT " .. report(g))
  if WANT == "bug" then
    if D.far < LONG then return false, "bug not reproduced: the guard did not stand; " .. report(g) end
    return true, "bug reproduced: the guard stood out of gun range; " .. report(g)
  end
  -- The enemy needs 1.5 s from the first move to the pill and a shell flies
  -- 0.8 s, so shots can not save the pill here. The guard must be in range
  -- and fight: at least two hits.
  if D.far >= LONG then return false, "the guard stood out of gun range; " .. report(g) end
  if not D.arm or D.arm > 30 then return false, "the guards did not hit the enemy tank twice; " .. report(g) end
  return true, "the guards were in range and fought; " .. report(g)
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
