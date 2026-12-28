-- fallback_refuel_off -- a bot sent home to refuel does not turn back for a
-- fallback build.
--
-- THE CASE. Debug session 20261228_022417_1__2v2_combined_ML (Build and Defend
-- East), part 7, bot0 brain t=15831 to 16679: an attacker with one pill aboard,
-- armour 5 and no shells went home to base #8 (124,114). The front fallback
-- clock (C.PLACE_FRONT_FALLBACK, 10 s) ran all the way there. At t=16350, with
-- armour 15 and still no shells, the fallback row (cost 1) took it off the
-- base, and the pill went down at (116,126), 8 squares from the nearest
-- defender pill, out of range of all of them.
--
-- THE FIX. C.PLACE_FALLBACK_FREE_CLOCK (off by default): the clock runs only
-- while the bot is free to build, so refuelling does not use up the front try.
--
-- THE ARENA copies the game at t=15831: the land, the 12 pills on the field or
-- in a tank, their armour, the bases and our tank. One idle tank stands for
-- the defenders and one for the attacker who carried a pill.
--
-- THIS ARENA: the knob is off.
-- PASS: the old behaviour: the pill goes down 8 or more squares from every
-- defender pill, by a tank with no shells.
-- GATE: ticks=9600 bots=0 ai=yesfull gametype=open seed=2
-- GATE: print2=PLACE_FALLBACK t=\d+ step=1

local KNOB = "false"
local ON = false
local WINDOW = 9000          -- ticks, 100 a second
local P0, FOE, ALLY = 0, 1, 2
-- The attackers' orders of BuildAndDefendEast.scenario.lua.
local ORDERS = "horde=1;normal=1;portfolio=0/25/75;noblitz;cfg=PLACE_FALLBACK_FREE_CLOCK=" .. KNOB
local TANK = { x = 112, y = 111, dir = 190, armour = 5, shells = 0, mines = 35, trees = 17 }
local CARRIED, ALLY_PILL = 10, 12
-- Script n = the game's pill number + 1, but 11 is the game's #11. 12 is in an
-- idle ally's tank at the back: the team's reserve pill, so ours is to build.
local PILLS = {
  { o = FOE, a = 15 }, { o = FOE, a = 15 }, { o = FOE, a = 15 }, { o = FOE, a = 15 },
  { o = FOE, a = 7 }, { o = FOE, a = 15 }, { o = FOE, a = 12 }, { o = FOE, a = 15 },
  { o = P0, a = 15 }, { o = P0 }, { o = P0, a = 15 }, { o = ALLY },
}

local frame, phase, start = 0, "setup", nil
local spawned = {}
local placed, stock

local function say(f, ...) game.log("FBR " .. string.format(f, ...)) end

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
        g.set_base_stock(i, i == 9 and 30 or 90, 90, 90)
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
    if ON then verdict(placed.d < 8 and placed.shells > 0, s)
    else verdict(placed.d >= 8 and placed.shells == 0, s) end
  end
end
