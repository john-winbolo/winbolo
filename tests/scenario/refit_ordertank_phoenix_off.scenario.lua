-- refit_ordertank_phoenix_off -- bug: the bot leaves a person's order to fight a tank
-- Copied from 20261229_024734 part 6, round 2 at 9:09 (bot t=27440), Oil Rig.
-- A person (seat 4) orders p13 to attack pill #2 (103,140). Enemy p9 stands five
-- squares away. Before: the attack_tank row beats the ordered goal, p13 fights p9,
-- drops from 35 to 5 armour and first shoots the pill 25 s later. After: p13 takes the pill,
-- backs off to cover when a tank hits it, goes back and kills the pill.
-- p9, p10 and p13 run the real brain. The other seats are held in place.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=4000 bots=0 ai=yesfull gametype=open seed=2 

local TOKENS  = "cfg=ORDER_NO_TANK_FIGHT=false;cfg=ORDER_COST_REFRESH_TICKS=0"
local WANT    = "bug"      -- "bug" or "fix"
local TAG     = "OTANK"
local RUN_END = 2700       -- engine ticks after the start

-- Index = the bot log's pill # (the viewer's number is one more). o = owner
-- seat, 255 = neutral. c = the seat that carries it.
local PILLS = {
  [0] = { x = 118, y = 126, o = 9, a = 15 },
  [1] = { x = 129, y = 126, o = 4, a = 5 },
  [2] = { x = 103, y = 140, o = 9, a = 15 },
  [3] = { x = 125, y = 139, o = 4, a = 13 },
  [4] = { x = 112, y = 137, o = 4, a = 7 },
  [5] = { x = 117, y = 139, o = 4, a = 8 },
  [6] = { x = 119, y = 143, o = 4, a = 0, c = 4 },
  [7] = { x = 117, y = 141, o = 4, a = 14 },
  [8] = { x = 143, y = 120, o = 4, a = 14 },
  [9] = { x = 120, y = 134, o = 13, a = 15 },
  [10] = { x = 113, y = 113, o = 4, a = 12 },
  [11] = { x = 119, y = 114, o = 4, a = 12 },
  [12] = { x = 121, y = 118, o = 4, a = 0, c = 4 },
  [13] = { x = 125, y = 122, o = 4, a = 13 },
  [14] = { x = 113, y = 141, o = 4, a = 15 },
  [15] = { x = 125, y = 133, o = 4, a = 9 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 9, 4, 4, 4 },
  [1] = { 4, 26, 26, 26 },
  [2] = { 4, 29, 15, 44 },
  [3] = { 4, 90, 21, 90 },
  [4] = { 4, 90, 90, 90 },
  [5] = { 4, 90, 90, 90 },
  [6] = { 9, 27, 57, 90 },
  [7] = { 4, 90, 90, 90 },
  [8] = { 4, 71, 69, 90 },
  [9] = { 4, 84, 69, 89 },
  [10] = { 4, 24, 39, 39 },
  [11] = { 4, 45, 45, 50 },
  [12] = { 4, 89, 22, 78 },
  [13] = { 4, 90, 90, 90 },
  [14] = { 13, 90, 90, 90 },
  [15] = { 13, 90, 90, 90 },
}
local REAL  = { [9] = true, [10] = true, [13] = true }   -- seats that run the real brain
local TANKS = {   -- stocks only for the seats in REAL
  [4] = { x = 110, y = 140, dir = 230, team = 1 },
  [9] = { x = 114, y = 128, dir = 205, team = 2, armour = 40, shells = 16, mines = 7, trees = 20 },
  [10] = { x = 102, y = 134, dir = 17, team = 2, armour = 40, shells = 0, mines = 0, trees = 4 },
  [13] = { x = 113, y = 133, dir = 225, team = 1, armour = 35, shells = 21, mines = 0, trees = 1 },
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

local NAMES = { [13] = "HELM p13", [9] = "HELM p9", [10] = "HELM p10", [4] = "human p4" }
local BOT, BOSS, PILL = 13, 4, 2
function case_start(g)
  g.say(BOSS, "!bot chat on")
end
local function pill_arm(g) local p = g.pill(PILL + 1); return p and p.armour or -1 end
function case_tick(g, tick, rt)
  if not A.said and rt >= 20 then A.said = true; g.say(BOSS, "!attack " .. PILL) end
  local t = g.tank(BOT)
  if t and not t.dead then
    A.min = math.min(A.min or 99, t.armour)
    if t.armour < (A.last or t.armour) then
      A.hits = (A.hits or 0) + 1
      g.log(string.format("%s_HIT +%d arm=%d at=(%d,%d)", TAG, rt, t.armour, t.mx, t.my))
    end
    A.last = t.armour
  end
  if not A.shot and pill_arm(g) < PILLS[PILL].a then A.shot = tick; g.log(TAG .. "_PILL_SHOT +" .. rt) end
  return nil
end
function case_end(g)
  local r = string.format("p13_hits=%d min_armour=%s p13_died=%s pill3_first_shot=%s pill3_armour=%d taken=%s", A.hits or 0,
    tostring(A.min), rel(A.died[BOT]), rel(A.shot), pill_arm(g), rel(A.pick and A.pick[PILL] and A.pick[PILL].t))
  g.log(TAG .. "_RESULT " .. r)
  if WANT == "bug" then
    return (not A.shot or A.shot - A.start > 2000) and (A.min or 99) <= 10, "the order must lose to the tank fight; " .. r
  end
  return pill_arm(g) == 0 and not A.died[BOT], "the ordered pill must die and p13 live; " .. r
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
