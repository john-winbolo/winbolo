-- refit_repairsplit_off -- HELM with REPAIR_SPLIT_FALLBACK=false: expected to
--   show the bug; HELM's damaged pill #15 at (123,124) is near p0, p0 has
--   trees and its builder aboard, and nobody repairs the pill.
-- REFIT pair refit_repairsplit_off / refit_repairsplit_on (2026-12-20).
--
-- Andrew, Dec 20 2026, on hvm23 r01_g19_chew (seed 12149119, HELM p0-1 vs
-- MAST p2-3, Chew Toy 3 Corners), engine tick 32838: "how come helm p0
-- didn't just repair pill? he was very close, had trees, builder in tank."
--
-- THE CASE, g19 p0 (HELM). MAST shoots HELM's pill #15 (Log Viewer #16) on
-- (123,124) from 13 to 11 armour at engine 32524-32548. At brain 16280
-- (engine ~32560) p0 is on (121,117) with 14 trees, a pill aboard and its
-- builder in the tank, on a haul flee to base (126,109). The repair_pill
-- split (goals.lua pool 5) takes the tank goal's row to INF: "builder_can
-- (leash 11, eta 187)". Then the builder pool refuses the topup 15 times
-- (brain 16276-16476: below_min_score 19.5 < 20, trip_race, out_of_leash
-- 11.0-15.3). The pool's trip has the walk back to the tank's PREDICTED
-- square on the base route, so it grows as p0 drives away. Neither side
-- takes the job; the pill stays at 11.
--
-- THE START, engine 32560 (brain ~16280), the moment of the split. A start
-- at engine 31000 (pill 13/15) was tried 3 times: the fresh MAST brains
-- never shot the pill, so the case never came. Here the pill is 11/15 as
-- in g19 (MAST's g19 fire, from the dump); p0 is on (121,117) with 14
-- trees, armour 20, pill #7 aboard and its builder in the tank. Nothing
-- about the pill is scripted.
--
-- THE MAP, maps/refit_repairsplit_off.map (the pair's maps are the same
-- file), is g19's whole field at engine 32560 from the series' brainrec.btr
-- (debug series 20261220_201249_1, part 4). It is p0's view of the terrain.
--
-- THE STATE (engine 32560, from the .wbv via Log Viewer -dump): every
-- pill's square, owner and armour; the pills in tanks; every base's owner
-- and stock; all 4 tanks' squares, headings and stocks. No pill anger,
-- health or damage is scripted.
-- One stock differs from g19: p0 starts with armour 25 and shells 20, not 20
-- and 16. With learned goals on (the default bot) and g19's stock, p0 drives
-- to its base for armour and shells for the whole window, so the on side has
-- no free bot to repair with. With 40 shells or armour 30 / shells 24 the old
-- rule repairs too.
--
-- THE TANKS: all four run the real brain, fresh, from their g19 squares.
-- p0 and p1 are HELM; p2 and p3 are MAST (preset=mast), on g19's teams
-- (p0+p1, p2+p3). Nothing is held and nothing is scripted after the start.
-- One goal is hard-coded: p1 gets cfg=TEST_FORCE_GOAL=attack_pill:137:138
-- (MAST pill #1). In g19 p1 was busy: it fought p2 near (128,132)
-- (attack_tank, kill_lgm), then drove east to (141,128). Its own pool
-- refused #15 the same way (REPAIR_SPLIT REJECT eta 85 at brain 16279, then
-- below_min_score and trip_race as it drove off). A fresh, idle p1 repairs
-- #15 at once (3 runs, +440), which is not g19's play. The forced goal
-- sends p1 east and south, away from #15, as in g19. Both arenas force it.
--
-- PASS (the script verdict). The case starts when pill #15 is HELM's and
-- has 11 armour or less (missing 4+, a pool topup). Within WINDOW engine
-- ticks of that:
--   off (WANT bug): no HELM builder repairs #15.
--   on  (WANT fix): a HELM builder repairs #15, and that builder does not
--                   die before the end.
-- No case (the pill never drops to 11) fails both: the arena did not stage
-- g19's play.
-- The pair differs only in TOKENS/WANT: off runs
-- cfg=REPAIR_SPLIT_FALLBACK=false, on runs the HELM default (true).
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=5000 bots=0 ai=yesfull gametype=tournament seed=42

local TOKENS = "cfg=REPAIR_SPLIT_FALLBACK=false"
local ENEMY  = "preset=mast"
local P1GOAL = "cfg=TEST_FORCE_GOAL=attack_pill:137:138"   -- p1's g19 role: busy east/south, away from #15
local WANT   = "bug"          -- "bug" or "fix"
local TAG    = "REPAIRSPLIT"

local RUN_END = 4000          -- engine ticks after the start (40 s)
local WINDOW  = 1500          -- engine ticks after the case starts (15 s); later the old rule repairs too (+2006)
local PILL    = 15            -- brain pill # (Log Viewer #16)
local PX, PY  = 123, 124
local CASE_HP = 11            -- the case: armour at or below this

-- g19 engine 32560. Index = brain pill # (Log Viewer # - 1). o = owner seat,
-- 255 = neutral. c = the seat carrying it.
local PILLS = {
  [0] = { x = 128, y = 131, o = 2, a = 0, c = 2 },
  [1] = { x = 137, y = 138, o = 2, a = 15 },
  [2] = { x = 113, y = 130, o = 2, a = 0, c = 2 },
  [3] = { x = 135, y = 140, o = 2, a = 15 },
  [4] = { x = 120, y = 121, o = 0, a = 15 },
  [5] = { x = 117, y = 117, o = 0, a = 15 },
  [6] = { x = 117, y = 122, o = 1, a = 15 },
  [7] = { x = 116, y = 125, o = 0, a = 0, c = 0 },
  [8] = { x = 133, y = 132, o = 1, a = 15 },
  [9] = { x = 119, y = 123, o = 1, a = 15 },
  [10] = { x = 108, y = 127, o = 3, a = 15 },
  [11] = { x = 127, y = 141, o = 3, a = 0, c = 3 },
  [12] = { x = 121, y = 127, o = 3, a = 15 },
  [13] = { x = 125, y = 140, o = 3, a = 15 },
  [14] = { x = 141, y = 128, o = 1, a = 15 },
  [15] = { x = 123, y = 124, o = 1, a = 11 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 0, 8, 8, 8 },
  [1] = { 2, 90, 75, 90 },
  [2] = { 3, 24, 24, 24 },
  [3] = { 2, 87, 90, 90 },
  [4] = { 2, 60, 80, 90 },
  [5] = { 2, 72, 74, 90 },
  [6] = { 3, 78, 77, 90 },
  [7] = { 3, 90, 90, 90 },
  [8] = { 1, 90, 64, 90 },
  [9] = { 1, 90, 90, 90 },
  [10] = { 1, 90, 90, 90 },
  [11] = { 0, 90, 69, 90 },
  [12] = { 0, 90, 90, 90 },
  [13] = { 0, 16, 16, 16 },
  [14] = { 1, 90, 49, 90 },
  [15] = { 0, 90, 86, 90 },
}
local TANKS = {
  [0] = { x = 121, y = 117, dir = 28, team = 1 },
  [1] = { x = 128, y = 122, dir = 119, team = 1 },
  [2] = { x = 128, y = 132, dir = 171, team = 2 },
  [3] = { x = 113, y = 131, dir = 216, team = 2 },
}
local STOCKS = {
  [0] = { armour = 25, shells = 20, mines = 0, trees = 14 },
  [1] = { armour = 40, shells = 23, mines = 0, trees = 5 },
  [2] = { armour = 25, shells = 20, mines = 40, trees = 14 },
  [3] = { armour = 15, shells = 18, mines = 21, trees = 17 },
}

local ALL = { 0, 1, 2, 3 }

local frame, phase = 0, "setup"
local A = { start = nil, pos = nil, case_at = nil, min_hp = nil, hp = nil,
            repairs = {}, fixed_by = nil, fixed_at = nil, mandied = {}, man = {},
            built = {} }

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

function on_choose_start(g, p) return (p % 4) + 1 end

function can_die(g, kind, n, killer, cause, pill)
  if phase ~= "run" and (kind == "tank" or kind == "builder") then return false end
  return nil
end

function can_build(g, p, action, x, y, n)
  if phase ~= "run" then return false end
  return nil
end

function on_built(g, p, action, x, y, scripted)
  if phase ~= "run" or p > 1 then return end
  g.log(string.format("%s_BUILT t=%d (+%s) p%d %s (%d,%d)", TAG, g.tick(), rel(g.tick()), p,
    tostring(action), x, y))
  if action == "repair" and x == PX and y == PY then
    A.repairs[#A.repairs + 1] = string.format("p%d+%s", p, rel(g.tick()))
    if A.case_at and not A.fixed_at and g.tick() - A.case_at <= WINDOW then
      A.fixed_by, A.fixed_at = p, g.tick()
    end
  elseif p == 0 then
    A.built[#A.built + 1] = string.format("%s(%d,%d)", tostring(action), x, y)
  end
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if phase ~= "run" or p > 1 or A.mandied[p] then return end
  A.mandied[p] = g.tick()
  g.log(string.format("%s_BUILDER_DIED t=%d (+%s) p%d killer=%s at=(%s,%s)", TAG, g.tick(),
    rel(g.tick()), p, tostring(killer), tostring(mx), tostring(my)))
end

function on_tank_killed(g, p, killer, cause, scripted)
  if phase ~= "run" then return end
  g.log(string.format("%s_TANK_DIED t=%d (+%s) p%d killer=%s cause=%s", TAG, g.tick(), rel(g.tick()),
    p, tostring(killer), tostring(cause)))
end

function on_pill_placed(g, n, p, armour, scripted)
  if phase ~= "run" then return end
  g.log(string.format("%s_PILL_PLACED t=%d (+%s) #%d by p%d", TAG, g.tick(), rel(g.tick()), n - 1, p))
end

function on_pill_picked_up(g, n, p, scripted)
  if scripted or phase ~= "run" then return end
  g.log(string.format("%s_PICKUP t=%d (+%s) #%d by p%d", TAG, g.tick(), rel(g.tick()), n - 1, p))
end

local function set_world(g)
  for i, s in pairs(PILLS) do
    local n = i + 1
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
  for i, b in pairs(BASES) do
    g.set_base_owner(i + 1, b[1], true)
    g.set_base_stock(i + 1, b[2], b[3], b[4])
  end
end

function on_tick(g, tick)
  frame = frame + 1
  -- g19's sides: p0, p1 allied (team 1), p2, p3 allied (team 2). A spawned
  -- bot starts on a team of its own, so the teams are set every frame.
  if frame <= 400 then
    for _, p in ipairs(ALL) do if g.tank(p) then g.set_team(p, TANKS[p].team) end end
  end
  if phase == "setup" then
    if frame == 30 then set_world(g) end
    if frame == 40 then
      for _, p in ipairs(ALL) do
        local mast = p >= 2
        local u, err = g.spawn_bot{ slot = p, name = (mast and "MAST p" or "HELM p") .. p, team = TANKS[p].team,
                                    start = (p % 4) + 1, init = g.init_tokens(mast and ENEMY or (p == 1 and (TOKENS ~= "" and TOKENS .. "," or "") .. P1GOAL or TOKENS)) }
        if u == nil then g.log(TAG .. " spawn_bot(p" .. p .. ") failed: " .. tostring(err)) end
      end
      phase = "wait"
    end
    return
  end
  if phase == "wait" then
    for _, p in ipairs(ALL) do if not g.tank(p) then return end end
    set_world(g)
    for _, p in ipairs(ALL) do
      local s = TANKS[p]
      g.teleport(p, s.x, s.y, s.dir); g.set_speed(p, 0); g.set_boat(p, false)
      g.set_stocks(p, STOCKS[p])
    end
    A.start = g.tick()
    g.log(string.format("%s_START t=%d p0=(%d,%d) pill#%d=%d want=%s tokens=%s", TAG, A.start,
      TANKS[0].x, TANKS[0].y, PILL, PILLS[PILL].a, WANT, TOKENS))
    phase = "run"
    return
  end
  if phase ~= "run" then return end
  local rt = tick - A.start
  -- The pill: armour changes, and the case start (HELM's, at CASE_HP or less).
  local pl = g.pill(PILL + 1)
  if pl then
    local hp = pl.in_tank and -1 or pl.armour
    if hp ~= A.hp then
      A.hp = hp
      g.log(string.format("%s_PILL +%d #%d hp=%d owner=%s in_tank=%s", TAG, rt, PILL, hp,
        tostring(pl.owner), tostring(pl.in_tank)))
    end
    if not pl.in_tank and (pl.owner == 0 or pl.owner == 1) then
      if not A.min_hp or pl.armour < A.min_hp then A.min_hp = pl.armour end
      if not A.case_at and pl.armour <= CASE_HP then
        A.case_at = tick
        local m0 = g.tank(0)
        g.log(string.format("%s_CASE +%d #%d hp=%d p0=(%s,%s) tr=%s", TAG, rt, PILL, pl.armour,
          tostring(m0 and m0.mx), tostring(m0 and m0.my), tostring(m0 and m0.trees)))
      end
    end
  end
  local m0 = g.tank(0)
  if m0 and not m0.dead then
    local key = m0.mx * 256 + m0.my
    if key ~= A.pos then
      A.pos = key
      g.log(string.format("%s_POS +%d p0=(%d,%d) arm=%d sh=%d tr=%d", TAG, rt,
        m0.mx, m0.my, m0.armour, m0.shells, m0.trees))
    end
  end
  for p = 0, 1 do
    local b = g.builder(p)
    if b and b.state ~= A.man[p] then
      A.man[p] = b.state
      g.log(string.format("%s_MAN +%d p%d builder %s at (%d,%d) job=%s", TAG, rt, p, b.state,
        b.mx, b.my, tostring(b.job)))
    end
  end
  local done = rt >= RUN_END or (A.case_at and tick - A.case_at >= WINDOW)
  if done then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local died = A.fixed_by and A.mandied[A.fixed_by]
  local s = string.format("case=+%s min_hp=%s repairs=%s fixed_by=%s fixed=+%s fixer_builder_died=%s p0_builder_died=+%s",
    A.case_at and rel(A.case_at) or "-", tostring(A.min_hp),
    (#A.repairs > 0) and table.concat(A.repairs, ",") or "-",
    A.fixed_by and ("p" .. A.fixed_by) or "-", rel(A.fixed_at),
    died and ("+" .. rel(died)) or "-", rel(A.mandied[0]))
  -- A separate line: the gate drops a log line past its length cap.
  g.log(string.format("%s_P0_BUILT %s", TAG, (#A.built > 0) and table.concat(A.built, ",") or "-"))
  g.log(string.format("%s_END t=%d (+%s)", TAG, g.tick(), rel(g.tick())))
  g.log(TAG .. "_RESULT " .. s)
  if not A.case_at then
    return false, "no case: pill #15 never dropped to " .. CASE_HP .. " (arena did not stage g19): " .. s
  end
  if WANT == "bug" then
    local bug = A.fixed_at == nil
    return bug, (bug and "no HELM builder repaired #15 (the bug shows): " or "#15 was repaired: ") .. s
  end
  local ok = A.fixed_at ~= nil and not died
  return ok, s
end
