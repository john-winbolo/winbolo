-- fallback_repair_off -- the drive to repair a pill does not use up the time
-- for a front build.
--
-- THE CASE. Debug session 20261228_022417_1__2v2_combined_ML (Build and Defend
-- East), part 13, bot0 brain t=42800 to 43300: an attacker with one pill
-- aboard drove from base #8 (124,114) to our pill #11 (111,119) and sent its
-- builder out to repair it. The front fallback clock (C.PLACE_FRONT_FALLBACK,
-- 10 s) ran all that time. While the builder was out the front spot (105,118)
-- won the pool; the tank waited for him, and 2 ticks after he was back the
-- fallback tile took the front spot's place.
--
-- THE FIX. C.PLACE_FALLBACK_FREE_CLOCK (off by default): the clock runs only
-- while the bot is free to build, so a repair does not use up the front try.
--
-- THE ARENA copies the game at t=42800: the land, the pills on the field, their
-- armour, the bases and our tank. One idle tank stands for the defenders and
-- one for the attacker who carried the team's reserve pill. Our tank starts 10
-- squares east of base #8, not on it: the longer drive stands for the 2 s the
-- game's tank stayed to refuel, so the 10 s end on the way to the repair as
-- they did there.
--
-- THIS ARENA: the knob is off.
-- PASS: the old behaviour: the pill goes down on a fallback tile, 8 or more
-- squares from every defender pill.
-- GATE: ticks=9600 bots=0 ai=yesfull gametype=open seed=2
-- GATE: print2=PLACE_FALLBACK t=\d+ step=1

local KNOB = "false"
local ON = false
local WINDOW = 9000          -- ticks, 100 a second
local P0, FOE, ALLY = 0, 1, 2
-- The attackers' orders of BuildAndDefendEast.scenario.lua.
local ORDERS = "horde=1;normal=1;portfolio=0/25/75;noblitz;cfg=PLACE_FALLBACK_FREE_CLOCK=" .. KNOB
local TANK = { x = 134, y = 114, dir = 55, armour = 25, shells = 20, mines = 40, trees = 24 }
local CARRIED, ALLY_PILL = 11, 15
-- Script n = the game's pill number + 1 up to 10; 11 is in our tank, 12, 13 and
-- 14 are the game's #11, #14 and #15, and 15 is in an idle ally's tank at the
-- back: the team's reserve pill, so ours is to build.
local PILLS = {
  { o = FOE, a = 7 },
  { o = FOE, a = 15 },
  { o = FOE, a = 15 },
  { o = FOE, a = 13 },
  { o = FOE, a = 15 },
  { o = FOE, a = 15 },
  { o = FOE, a = 15 },
  { o = FOE, a = 14 },
  { o = P0, a = 15 },
  { o = FOE, a = 15 },
  { o = P0 },
  { o = P0, a = 13 },
  { o = P0, a = 15 },
  { o = P0, a = 15 },
  { o = ALLY },
}

local frame, phase, start = 0, "setup", nil
local spawned = {}
local placed, stock

local function say(f, ...) game.log("FBP " .. string.format(f, ...)) end

function on_choose_start(g, p) return p == P0 and 7 or 1 end

local function foe_dist(g, x, y)
  local best = 99
  for n, s in ipairs(PILLS) do
    local q = g.pill(n)
    if s.o == FOE and q and not q.in_tank and q.armour > 0 then
      best = math.min(best, math.sqrt((q.x - x) ^ 2 + (q.y - y) ^ 2))
    end
  end
  return best
end

function on_pill_placed(g, n, p, armour, scripted)
  if scripted or phase ~= "run" or p ~= P0 or placed then return end
  local q, t = g.pill(n), g.tank(P0)
  placed = { t = g.tick() - start, x = q.x, y = q.y, d = foe_dist(g, q.x, q.y),
             armour = t.armour, shells = t.shells }
  say("tick %d pill placed at (%d,%d), %.1f from a defender pill, tank armour %d shells %d",
    placed.t, placed.x, placed.y, placed.d, placed.armour, placed.shells)
end

function on_tank_killed(g, p, killer, cause)
  if phase == "run" and p == P0 then say("tick %d tank killed by %s %s", g.tick() - start, tostring(killer), tostring(cause)) end
end

function on_tick(g, tick)
  frame = frame + 1
  if not spawned[FOE] and frame >= 2 then
    spawned[FOE] = true
    local u, err = g.spawn_bot{ slot = FOE, name = "Foe", brain = "../tests/brains/idle.lua", team = 1, start = 1 }
    if u == nil then say("spawn_bot(foe) failed: %s", tostring(err)) end
  end
  if not spawned[ALLY] and frame >= 4 then
    spawned[ALLY] = true
    local u, err = g.spawn_bot{ slot = ALLY, name = "Ally", brain = "../tests/brains/idle.lua", team = 2, start = 10 }
    if u == nil then say("spawn_bot(ally) failed: %s", tostring(err)) end
  end
  if not spawned[P0] and frame >= 6 then
    spawned[P0] = true
    local u, err = g.spawn_bot{ slot = P0, name = "HELM0", team = 2, start = 7, init = g.init_tokens(ORDERS) }
    if u == nil then say("spawn_bot(p0) failed: %s", tostring(err)) end
  end
  if frame <= 240 then g.set_team(P0, 2); g.set_team(FOE, 1); g.set_team(ALLY, 2) end
  if not g.tank(P0) or not g.tank(FOE) or not g.tank(ALLY) then return end
  if phase == "setup" then
    if frame == 60 or frame == 140 then
      g.teleport(FOE, 102, 125, 0); g.set_boat(FOE, false); g.set_speed(FOE, 0)
      for n, s in ipairs(PILLS) do
        if n ~= CARRIED and n ~= ALLY_PILL then
          g.set_pill_owner(n, s.o); g.set_pill_armour(n, s.a)
        end
      end
      for i = 1, 16 do
        g.set_base_owner(i, i <= 8 and FOE or P0, true)
        g.set_base_stock(i, i == 9 and 2 or 90, 90, 90)
      end
    end
    if frame == 140 then
      local ok, e = g.give_pill(P0, CARRIED)
      if not ok then say("give_pill refused: %s", tostring(e)) end
      ok, e = g.give_pill(ALLY, ALLY_PILL)
      if not ok then say("give_pill ally refused: %s", tostring(e)) end
      g.teleport(ALLY, 150, 126, 0); g.set_boat(ALLY, false)
      g.teleport(P0, TANK.x, TANK.y, TANK.dir); g.set_boat(P0, false)
      g.set_stocks(P0, { armour = TANK.armour, shells = TANK.shells, mines = TANK.mines, trees = TANK.trees })
      start = g.tick(); phase = "run"
      say("start tick %d %s", start, ORDERS)
    end
    return
  end
  if phase ~= "run" then return end
  local rt = tick - start
  if rt % 500 == 0 then
    local t = g.tank(P0)
    say("+%d tank (%d,%d) armour %d shells %d pills %d", rt, t.mx, t.my, t.armour, t.shells, t.pills or -1)
  end
  -- A little longer after the build, for the video.
  if rt >= WINDOW or (placed and rt >= placed.t + 500) then
    phase = "done"
    if not placed then verdict(false, "no pill placed in 90 s"); return end
    local s = string.format("placed at (%d,%d) +%d, %.1f from a defender pill, tank armour %d shells %d",
      placed.x, placed.y, placed.t, placed.d, placed.armour, placed.shells)
    if ON then verdict(placed.d < 8, s)
    else verdict(placed.d >= 8, s) end
  end
end
