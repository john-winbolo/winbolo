-- long_send_safe_off -- a build on safe ground: the builder goes from
-- beside the spot.
--
-- THE FEATURE. C.LONG_SEND (brains/GoalHunter/long_send.lua, Andrew,
-- 2026-12-28; on in HELM): the more allied bots there are, the farther a
-- bot sends its builder. For a build no hostile pill is in range
-- of, the plain rule drives the tank to the spot first; with 8 or more allied
-- bots the builder goes from up to 8 tiles.
--
-- THE CASE. Build and Defend East, debug session 20261228_022417_1, part 13,
-- bot0 brain t=42800: the land and bases of the game. The defenders keep
-- only their far pills, so the spot is safe.
-- Our HELM bot carries one pill and builds it. Eight allies stand at the back
-- and only talk (tests/brains/ally_talker.lua); one of them holds the reserve
-- pill, so the build is ours.
--
-- The build is a front fallback one. The free-time fallback clock would delay
-- it until after a pill fetch and a refuel, so that clock is pinned off.
--
-- THIS ARENA: the knob is off.
-- PASS: the pill is placed, and the builder left the tank at most 2 tiles from it.
-- GATE: ticks=9600 bots=0 ai=yesfull gametype=open seed=2
-- GATE: print2=PLACE_PILL_SETMODE\st=\d+\s.*ldist=[5-8]\.\d\s.*->\sno-dispatch

local KNOB = "false"
local ON = false
local WINDOW = 9000          -- ticks, 100 a second
local P0, FOE, ALLY = 0, 1, 2
local ALLIES = 8             -- slots 2 to 9, all talkers; the first holds the reserve pill
-- The attackers' orders of BuildAndDefendEast.scenario.lua.
local ORDERS = "horde=1;normal=1;portfolio=0/25/75;noblitz;cfg=LONG_SEND=" .. KNOB
  .. ";cfg=PLACE_FALLBACK_FREE_CLOCK=false"
local TANK = { x = 134, y = 114, dir = 55, armour = 25, shells = 20, mines = 40, trees = 24 }
local CARRIED, ALLY_PILL = 11, 15
-- Script n = the game's pill number + 1 up to 10; 11 is in our tank, 12, 13 and
-- 14 are the game's #11, #14 and #15, and 15 is in an idle ally's tank at the
-- back: the team's reserve pill, so ours is to build.
local FAR_X = 96   -- a defender pill east of this is taken off the map
local gone = {}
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
local placed
local out, sent = false, nil   -- the tank's square when the builder last left it

local function say(f, ...) game.log("LSP " .. string.format(f, ...)) end

function on_choose_start(g, p) return p == P0 and 7 or 1 end

local function foe_dist(g, x, y)
  local best = 99
  for n, s in ipairs(PILLS) do
    local q = g.pill(n)
    if s.o == FOE and q and not gone[n] and not q.in_tank and q.armour > 0 then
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
  for i = 1, ALLIES do
    local p = ALLY + i - 1
    if not spawned[p] and frame >= 6 + 4 * i then
      spawned[p] = true
      local u, err = g.spawn_bot{ slot = p, name = "Ally" .. i, brain = "../tests/brains/ally_talker.lua", team = 2, start = 10 }
      if u == nil then say("spawn_bot(ally %d) failed: %s", i, tostring(err)) end
    end
  end
  if not spawned[P0] and frame >= 6 then
    spawned[P0] = true
    local u, err = g.spawn_bot{ slot = P0, name = "HELM0", team = 2, start = 7, init = g.init_tokens(ORDERS) }
    if u == nil then say("spawn_bot(p0) failed: %s", tostring(err)) end
  end
  if frame <= 240 then g.set_team(P0, 2); g.set_team(FOE, 1)
    for i = 1, ALLIES do g.set_team(ALLY + i - 1, 2) end
  end
  for p = 0, ALLY + ALLIES - 1 do if not g.tank(p) then return end end
  if phase == "setup" then
    if frame == 60 or frame == 140 then
      g.teleport(FOE, 102, 125, 0); g.set_boat(FOE, false); g.set_speed(FOE, 0)
      for n, s in ipairs(PILLS) do
        if n ~= CARRIED and n ~= ALLY_PILL then
          local q = g.pill(n)
          if gone[n] then
            -- off the map already
          elseif (s.o == FOE and q.x >= FAR_X) then
            g.remove_pill(n); gone[n] = true
          else
            g.set_pill_owner(n, s.o); g.set_pill_armour(n, 15)
          end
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
      for i = 1, ALLIES do g.teleport(ALLY + i - 1, 150, 110 + 2 * i, 0); g.set_boat(ALLY + i - 1, false) end
      g.teleport(P0, TANK.x, TANK.y, TANK.dir); g.set_boat(P0, false)
      g.set_stocks(P0, { armour = TANK.armour, shells = TANK.shells, mines = TANK.mines, trees = TANK.trees })
      start = g.tick(); phase = "run"
      say("start tick %d %s", start, ORDERS)
    end
    return
  end
  if phase ~= "run" then return end
  local rt = tick - start
  local bl, tk = g.builder(P0), g.tank(P0)
  local isout = bl and bl.state == "going" or false
  if isout and not out and not placed then sent = { x = tk.mx, y = tk.my, t = rt } end
  out = isout
  if rt % 500 == 0 then
    local t = g.tank(P0)
    say("+%d tank (%d,%d) armour %d shells %d pills %d", rt, t.mx, t.my, t.armour, t.shells, t.pills or -1)
  end
  -- A little longer after the build, for the video.
  -- With the knob on he is sent at +1358 from 8 tiles.
  if sent and not placed and (sent.x - 109) ^ 2 + (sent.y - 128) ^ 2 > 4 then
    phase = "done"; verdict(false, string.format("sent +%d from (%d,%d)", sent.t, sent.x, sent.y)); return
  end
  if rt >= 2200 and not placed then
    phase = "done"; verdict(true, "22 s: no builder sent from a distance"); return
  end
  if rt >= WINDOW or (placed and rt >= placed.t + 500) then
    phase = "done"
    if not placed then verdict(false, "no pill placed in 90 s"); return end
    if not sent then verdict(false, "the builder was never seen on the way"); return end
    local d = math.sqrt((placed.x - sent.x) ^ 2 + (placed.y - sent.y) ^ 2)
    local s = string.format("placed at (%d,%d) +%d, sent +%d from (%d,%d), %.1f tiles away",
      placed.x, placed.y, placed.t, sent.t, sent.x, sent.y, d)
    if ON then verdict(d >= 4, s)
    else verdict(d <= 2, s) end
  end
end
