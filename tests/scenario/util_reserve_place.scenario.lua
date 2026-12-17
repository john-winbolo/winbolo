-- util_reserve_place -- a team over its utility reserve places one pill.
--
-- THE FEATURE. As util_reserve_hold: C.PP_UTIL_PER_PILLS = 8 (commit
-- 973752673) makes the team's utility target ceil(team pills / 8), and the
-- util-reserve guard (goals.lua, PLACE_HOLD_UTIL) keeps a single carried
-- pill while team utility <= that target.
--
-- THE CASE. The util_reserve_hold layout with 9 placed pills, 2 in p0's
-- tank and 1 in p1's: 12 pills, target 2, team utility 3 > 2. So one pill
-- goes down (p0 also passes the multi-carry bypass), and then utility is
-- 2 <= 2 and both bots hold the rest.
--
-- WHAT IS SCRIPTED, WHAT IS MEASURED: as util_reserve_hold.
--
-- PASS: exactly one pill placed in the WATCH window (1 min after the
-- setup), and the brain printed PLACE_HOLD_UTIL (the hold after it).
--
-- THE SPARE PILL RACE (fixed). In run r1 (2026-12-10, before the fix) both
-- bots placed 16 ticks apart: each saw utility 3 > 2 on its own, so both
-- spent the one surplus pill and the team ended at utility 1, under its
-- target of 2. C.UTIL_RESERVE_TEAM_VIEW (place_pending.team_util): p1
-- counts p0's 2nd carried pill (and any ally's pending placement) as
-- placed, so p1 holds and p0 (2 aboard) places the one pill.
--
-- FRONT TARGET. The first layout had no enemy pill and no base (the map has
-- 0 pills and 0 bases; bases would not stamp influence here anyway with
-- more than C.INF_BASES_MAX_LIVE_PILLS = 4 live pills). With
-- C.PLACE_FRONT_NEED_TARGET a front tile needs a hostile / neutral pill or
-- hostile base within 8 tiles, so every front tile lost its credit
-- (PLACE_FRONT_NOTARGET nearest=none), back was over target, and the scan
-- found nothing (PLACE_NO_SPOT). Every placement was the forced
-- PLACE_FALLBACK at front_fail_ticks=1291. Now two foe pills stand 26 tiles
-- east, the bots have 0 shells (no take), and the tanks start on the east
-- side of the ring: HELM's scan is the tank square only (PLACE_STRATEGIC_V2
-- turns off the pill-line square), and from the old start west of centre
-- the front band was out of reach. The placement is now a strategic pick
-- (PSV2 focus on the foe pill, origin=strategic), no PLACE_FALLBACK.
--
-- No _off twin. With PP_UTIL_PER_PILLS=0 the reserve is 0 and all three
-- pills go down, which util_reserve_hold_off already shows for this layout
-- (both carried pills placed). It would test nothing new.
--
-- Clock: game.tick() counts 100 a second (README, "The clock doubled").
--
-- GATE: ticks=7000 bots=0 ai=yesfull gametype=open
-- GATE: print2=PLACE_HOLD_UTIL

URH_WANT = "one"
URH_RING_N = 9
URH_CARRY = { [0] = 2, [1] = 1 }

local FOE_BRAIN = "../tests/brains/idle.lua"
local P0, P1, FOE = 0, 1, 2
local PINS = "cfg=TANK_COMBAT_ENABLED=false;cfg=PILL_REPOSITION_ENABLED=false"
local C0 = { x = 140, y = 127 }            -- the middle of the field
local TANKS = { [0] = { 12, -2 }, [1] = { 12, 2 } }   -- east side of the ring, facing the foe pills
local RING = { { 0, -9 }, { 7, -6 }, { 10, 1 }, { 7, 8 }, { 0, 10 },
               { -7, 8 }, { -10, 1 }, { -7, -6 }, { -4, -13 }, { 4, -13 } }
local WATCH = 6000
-- The foe's pills, east of the ring (see the FRONT TARGET note in
-- util_reserve_place): they stamp enemy influence, so a front line forms
-- between them and the ring, and they are the front targets the placement
-- scan needs. The bots get 0 shells (STOCKS) so they cannot take them.
local FOE_PILLS = { { 26, -3 }, { 26, 4 } }
local STOCKS = { armour = 40, shells = 0, trees = 40, mines = 0 }

local function opt(name, dflt)
  local v = rawget(_G, name)
  if v == nil then return dflt end
  return v
end

local CARRY = opt("URH_CARRY", { [0] = 1, [1] = 1 })   -- pills per tank

local frame = 0
local spawned = {}
local phase = "setup"
local A = { start = nil, placed = {}, carried0 = 0 }

local function tokens()
  local t = PINS
  local extra = opt("URH_TOKENS", "")
  if extra ~= "" then t = t .. ";" .. extra end
  return t
end

function on_choose_start(g, p) return 1 end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" and n == FOE then return false end
  return nil
end

function on_pill_placed(g, n, p, armour, scripted)
  if scripted then return end
  local t = g.tank(p)
  g.log(string.format("URH placed tick %d pill %d by p%d armour %d at=(%s,%s) carried_now=%s",
    g.tick(), n, p, armour, tostring(t and t.mx), tostring(t and t.my), tostring(t and t.pills)))
  if A.start and g.tick() <= A.start + WATCH then
    A.placed[#A.placed + 1] = { n = n, p = p, tick = g.tick() }
  end
end

function on_pill_picked_up(g, n, p, scripted)
  if scripted then return end
  g.log(string.format("URH pickup tick %d pill %d by p%d", g.tick(), n, p))
end

local function team_pills(g)
  local placed, carried = 0, 0
  for n = 0, 15 do
    local q = g.pill(n)
    if q and (q.owner == P0 or q.owner == P1) then
      if q.in_tank then carried = carried + 1 else placed = placed + 1 end
    end
  end
  return placed, carried
end

function on_tick(g, tick)
  frame = frame + 1
  for _, p in ipairs({ P0, P1 }) do
    if not spawned[p] and frame >= 2 + 2 * p then
      spawned[p] = true
      local u, err = g.spawn_bot{ slot = p, name = "HELM" .. p, team = 2, start = 1,
                                  init = g.init_tokens(tokens()) }
      if u == nil then g.log("URH spawn_bot(p" .. p .. ") failed: " .. tostring(err)) end
    end
  end
  if not spawned[FOE] and frame >= 6 then
    spawned[FOE] = true
    local u, err = g.spawn_bot{ slot = FOE, name = "Foe", brain = FOE_BRAIN, team = 1, start = 1 }
    if u == nil then g.log("URH spawn_bot(foe) failed: " .. tostring(err)) end
    g.log("URH tokens " .. tokens() .. " want=" .. opt("URH_WANT", "hold"))
  end
  if frame <= 240 then g.set_team(P0, 2); g.set_team(P1, 2); g.set_team(FOE, 1) end
  local t0, t1, tf = g.tank(P0), g.tank(P1), g.tank(FOE)
  if not t0 or not t1 or not tf then return end

  if phase == "setup" then
    if frame == 60 then
      local ok = g.fill_rect(C0.x - 28, C0.y - 26, C0.x + 38, C0.y + 22, g.TERRAIN.grass)
      g.log("URH field " .. tostring(ok))
    end
    if frame == 70 then
      for p = 0, 1 do
        g.teleport(p, C0.x + TANKS[p][1], C0.y + TANKS[p][2], 64)
        g.set_boat(p, false); g.set_speed(p, 0)
      end
    end
    if frame == 140 then
      -- after the fill has landed (a teleport onto the field at frame 70
      -- was refused: "the square will not take it")
      local ok, e = g.teleport(FOE, C0.x + 34, C0.y + 20, 192)
      g.set_boat(FOE, false); g.set_speed(FOE, 0)
      g.log("URH foe teleport " .. tostring(ok) .. " " .. tostring(e))
    end
    if frame == 150 then
      for i = 1, opt("URH_RING_N", #RING) do
        local d = RING[i]
        local n, e = g.add_pill(C0.x + d[1], C0.y + d[2], (i % 2 == 0) and P1 or P0, 15)
        if not n then g.log("URH add_pill ring " .. i .. " refused: " .. tostring(e)) end
      end
      for _, d in ipairs(FOE_PILLS) do
        local fn, fe = g.add_pill(C0.x + d[1], C0.y + d[2], FOE, 15)
        g.log("URH foe pill " .. tostring(fn) .. " " .. tostring(fe))
      end
      -- the carried pills start as placed pills far off, then go aboard
      A.give = {}
      local k = 0
      for p = 0, 1 do
        for _ = 1, CARRY[p] do
          k = k + 1
          local n, e = g.add_pill(C0.x - 26 + 2 * k, C0.y + 20, p, 15)
          if not n then g.log("URH add_pill carry refused: " .. tostring(e)) end
          A.give[#A.give + 1] = { p = p, n = n }
        end
      end
    end
    if frame == 154 then
      for _, gv in ipairs(A.give) do
        local ok, e = g.give_pill(gv.p, gv.n)
        if not ok then g.log("URH give_pill p" .. gv.p .. " #" .. tostring(gv.n) .. " failed: " .. tostring(e)) end
      end
      for p = 0, 1 do
        g.set_stocks(p, STOCKS)
        g.teleport(p, C0.x + TANKS[p][1], C0.y + TANKS[p][2], 64); g.set_speed(p, 0)
      end
      A.start = g.tick()
      local pl, ca = team_pills(g)
      A.carried0 = ca
      g.log(string.format("URH start tick %d team placed=%d carried=%d (p0 %s, p1 %s) reserve=ceil(%d/8)=%d",
        A.start, pl, ca, tostring(g.tank(P0).pills), tostring(g.tank(P1).pills),
        pl + ca, math.ceil((pl + ca) / 8)))
      phase = "run"
    end
    return
  end

  if (tick - A.start) % 1000 == 0 then
    local pl, ca = team_pills(g)
    g.log(string.format("URH state tick %d p0=(%d,%d) c%d p1=(%d,%d) c%d foe=(%d,%d) team placed=%d carried=%d",
      tick, t0.mx, t0.my, t0.pills or -1, t1.mx, t1.my, t1.pills or -1, tf.mx, tf.my, pl, ca))
  end
  if tick >= A.start + WATCH then
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local want = opt("URH_WANT", "hold")
  local c0, c1 = g.tank(P0).pills or -1, g.tank(P1).pills or -1
  local first = A.placed[1]
  local s = string.format("placed=%d c0=%d c1=%d%s", #A.placed, c0, c1,
    first and string.format(" first=p%d@%d", first.p, first.tick - (A.start or 0)) or "")
  g.log("URH_RESULT " .. want .. " " .. s)
  if want == "hold" then
    if #A.placed > 0 then return false, "a pill was placed while team util <= reserve; " .. s end
    if c0 ~= CARRY[0] or c1 ~= CARRY[1] then return false, "carried count changed; " .. s end
    return true, s
  elseif want == "one" then
    if #A.placed ~= 1 then return false, "want exactly 1 placement; " .. s end
    return true, s
  else   -- "place" (the _off twin) and "some": at least one placed
    if #A.placed == 0 then return false, "no pill placed with the reserve off; " .. s end
    return true, s
  end
end
