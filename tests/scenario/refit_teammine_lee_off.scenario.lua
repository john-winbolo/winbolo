-- refit_teammine_lee_off -- the old mine rule
-- Build and Defend East (2026-12-29), 7:10: Lee (p13) shot at the mines in front
-- of his own fort while a teammate's builder repaired a pill one square away.
-- Real map, pills, bases, positions and stocks. The mines of the game had blown
-- up already; here one is live, so that the shot shows. p3 stands in for the
-- human: his builder repairs pill #7 again and again.
-- C.DEMINE_SKIP_TEAM_MINES leaves a mine that a teammate laid alone, and
-- C.DEMINE_ALLY_LGM_TILES leaves a mine near a teammate's builder alone.
-- The map script's own orders to its bots (stay inside the line, leave the pills) are kept.
-- _off: both rules are off, and PASS means the bug is still reproduced.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=3000 bots=0 ai=yesfull gametype=open seed=2 print2=DEMINE_PUSH.*mine@.110

local TOKENS  = "cfg=STAY_AREA=82:111:109:141;cfg=PILL_PICKUP_OFF=true;cfg=PILL_REPAIR_OFF=true;cfg=DEMINE_ALLY_LGM_TILES=0;cfg=DEMINE_SKIP_TEAM_MINES=false"
local WANT    = "bug"      -- "bug" or "fix"
local TAG     = "LEEM"
local RUN_END = 500       -- engine ticks after the start

-- Index = the bot log's pill # (the viewer's number is one more). o = owner
-- seat, 255 = neutral. c = the seat that carries it.
local PILLS = {
  [0] = { x = 109, y = 129, o = 3, a = 0 },
  [1] = { x = 96, y = 126, o = 3, a = 15 },
  [2] = { x = 108, y = 120, o = 3, a = 14 },
  [3] = { x = 110, y = 122, o = 3, a = 0 },
  [4] = { x = 112, y = 135, o = 2, a = 0, c = 2 },
  [5] = { x = 111, y = 118, o = 1, a = 0 },
  [6] = { x = 109, y = 128, o = 3, a = 10 },
  [7] = { x = 109, y = 125, o = 3, a = 1 },
  [8] = { x = 114, y = 136, o = 1, a = 7 },
  [9] = { x = 112, y = 132, o = 2, a = 9 },
  [10] = { x = 112, y = 134, o = 1, a = 15 },
  [11] = { x = 112, y = 133, o = 7, a = 10 },
  [12] = { x = 111, y = 120, o = 1, a = 6 },
  [13] = { x = 154, y = 119, o = 1, a = 0, c = 1 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 13, 90, 90, 90 },
  [1] = { 3, 80, 81, 90 },
  [2] = { 13, 90, 90, 90 },
  [3] = { 13, 90, 90, 90 },
  [4] = { 13, 90, 90, 90 },
  [5] = { 13, 90, 90, 90 },
  [6] = { 13, 90, 90, 90 },
  [7] = { 13, 90, 90, 90 },
  [8] = { 1, 67, 90, 90 },
  [9] = { 1, 90, 90, 90 },
  [10] = { 1, 90, 90, 90 },
  [11] = { 1, 90, 90, 90 },
  [12] = { 1, 90, 90, 90 },
  [13] = { 1, 90, 90, 90 },
  [14] = { 1, 90, 90, 90 },
  [15] = { 1, 90, 90, 90 },
}
local REAL  = { [13] = true }   -- seats that run the real brain
local TANKS = {   -- stocks only for the seats in REAL
  [1] = { x = 118, y = 129, dir = 0, team = 2 },
  [2] = { x = 130, y = 121, dir = 72, team = 2 },
  [3] = { x = 107, y = 125, dir = 214, team = 1 },
  [7] = { x = 118, y = 124, dir = 157, team = 2 },
  [8] = { x = 124, y = 114, dir = 125, team = 2 },
  [13] = { x = 108, y = 127, dir = 62, team = 1, armour = 40, shells = 17, mines = 0, trees = 5 },
}

local MORTAL = {}   -- held seats the case lets die
local MATE_CAN_BUILD = {}   -- held seats whose builder the case sends
local frame, phase, spawned = 0, "setup", {}
local A = { start = nil, pos = {}, died = {}, still = {}, best = {} }
local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

function on_choose_start(g, p) return (p % 10) + 1 end

function can_die(g, kind, n, killer, cause, pill)
  if kind ~= "tank" and kind ~= "builder" then return nil end
  if phase ~= "run" or not (REAL[n] or MORTAL[n]) then return false end
  -- The pillboxes do not kill the teammate's builder: only Lee or a mine can.
  if kind == "builder" and MORTAL[n] and killer ~= 13 and cause ~= "mine" then return false end
  return nil
end

function can_build(g, p, action, x, y, n)
  if REAL[p] or MATE_CAN_BUILD[p] then return nil end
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
  for i = 0, 13 do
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

local NAMES = { [13] = "Lee" }
local LEE, MATE = 13, 3
local MX, MY = 110, 126          -- the teammate's live mine
local FORT = 7                   -- our pill (log #) one square from the mine
MORTAL[MATE] = true
MATE_CAN_BUILD[MATE] = true
local function mine_there(g) return g.map_tile(MX, MY).mine end
-- The mine goes down when the teammate's builder is out at the pill, so that a
-- shot at it hits him. Shown to all, like a mine that a tank drops: a mine shown
-- to nobody sends no event.
local function lay_mine(g, tick)
  local ok, e = g.place_mine(MX, MY, MATE, true)
  if not ok then g.log(TAG .. " place_mine refused: " .. tostring(e)); return end
  A.laid = tick
  g.log(string.format("%s_MINE_LAID +%s", TAG, rel(tick)))
end
function on_mine_explosion(g, mx, my, layer, scripted)
  if phase ~= "run" then return end
  A.boom = A.boom or g.tick()
  g.log(string.format("%s_MINE_BLOWN +%s (%d,%d) laid by %s", TAG, rel(g.tick()), mx, my, tostring(layer)))
end
function on_lgm_died(g, p, killer, mx, my, scripted)
  if phase ~= "run" then return end
  g.log(string.format("%s_BUILDER_DIED +%s p%d killer=%s at=(%s,%s)", TAG, rel(g.tick()), p, tostring(killer), tostring(mx), tostring(my)))
  if p == MATE then A.mate_lgm = A.mate_lgm or g.tick(); A.mate_killer = A.mate_killer or killer end
end
local function report(g)
  return string.format("mine_blown=%s mate_builder_died=%s killer=%s", rel(A.boom), rel(A.mate_lgm), tostring(A.mate_killer))
end
function case_tick(g, tick, rt)
  if A.mate_lgm then return nil end
  local m = g.builder(MATE)
  if m and m.state == "in_tank" then
    -- The teammate's builder repairs the pill again and again, as in the game.
    g.set_stocks(MATE, { armour = 40, shells = 20, mines = 0, trees = 40 })
    g.set_pill_armour(FORT + 1, 1)
    g.builder_order(MATE, "pill", PILLS[FORT].x, PILLS[FORT].y)
  elseif m and m.mx then
    local k = m.mx * 256 + m.my
    if k ~= A.mpos then A.mpos = k; g.log(string.format("%s_MATE_LGM +%d (%d,%d)", TAG, rt, m.mx, m.my)) end
    if not A.laid and math.abs(m.mx - PILLS[FORT].x) <= 1 and math.abs(m.my - PILLS[FORT].y) <= 1 then lay_mine(g, tick) end
  end
  return nil
end
function case_end(g)
  g.log(TAG .. "_RESULT " .. report(g))
  if not A.laid then return false, "setup: the mine was never laid" end
  local bad = A.boom ~= nil or (A.mate_lgm and A.mate_killer == LEE)
  if WANT == "bug" then
    if bad then return true, "bug reproduced: Lee shot the teammate's mine; " .. report(g) end
    return false, "bug not reproduced: Lee left the mine alone; " .. report(g)
  end
  if bad then return false, "Lee shot the teammate's mine; " .. report(g) end
  return true, "Lee left the teammate's mine alone; " .. report(g)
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
    -- The recording shows the teams about 2.5 s after the tanks come in.
    if g.tick() < 400 then for p = 0, 13 do if REAL[p] then hold(g, p) end end return end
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
