-- trip_race_wall_end -- the enemy is behind a wall end: the race sees the drive round it, refused.
--
-- THE FEATURE. C.BUILDER_TRIP_RACE (builder_keepout.lua, Andrew,
-- 2026-12-10; on in HELM, off in KEEL and MAST): the builder's trip (walk
-- out at the engine man speeds, the build, the walk back) is raced against
-- each visible enemy tank driving its A* path to the target. A trip tile is
-- danger when, at the builder's tick there, the enemy is within 7 tiles
-- with a clear shot. Send when danger tiles / trip tiles <= 0.50
-- (BUILDER_TRIP_RACE_MAX_DANGER).
--
-- THE CASE (Andrew, Dec 10). A long straight wall: 27 building squares on
-- row y=125, from x=110 to x=136. The enemy tank starts at (137,124), north
-- of the wall just past its east end: from there it has no shot line to
-- the target or the walk's east half (the wall is in the way), and it is 9
-- tiles from the target, so the 6-tile keep-out does not fire. A drive of
-- about 2 squares round the wall end (x=137) puts it within gun range (7)
-- of the walk's east half with a clear shot. (2026-12-10: moved from
-- (136,121); from there the reach race's worst-case drive gets no shot
-- before the trip ends, 0 of 5 samples, and the builder came back safe.) The wall also blocks every shot line from its north
-- side to our pill within 8 tiles, so the attacker must come round. Our
-- HELM bot (p0) is held at (123,129), south of the wall: 13 columns from
-- the enemy, so the enemy is inside its 29 x 29 view (a tank further off
-- is not seen and the race has nothing to race). Our pill at (130,129) has
-- armour 6 of 15, so the builder pool wants a top-up: a 7-tile walk out
-- along y=129 (4 rows south of the wall), the build, and the walk back. A check of the shot line from the
-- enemy's start only would call this trip safe.
--
-- The enemy is a real bot (the same brain) with the test-only order
-- cfg=TEST_FORCE_GOAL=attack_pill:130:129, so it does drive round the wall
-- end at our pill, and the recording shows its real path. It is held on
-- its square until the start, and it cannot die. Our bot has 40 trees and
-- 0 shells; TANK_COMBAT_ENABLED=false and PILL_REPOSITION_ENABLED=false on
-- p0. The enemy has TANK_COMBAT_ENABLED=false too, so it goes for the pill
-- (and the builder near it), not for our tank.
--
-- WHAT IS MEASURED (scenario side): the worn pill's armour and our builder
-- (engine). A builder out of the tank in the WATCH window is a send.
--
-- Clock: game.tick() counts 100 a second (README, "The clock doubled").
-- WATCH = 4000 ticks = 40 s of game time after the setup.
--
-- THIS ARENA. The race on. The predicted drive goes round the wall end and
-- most trip squares near the target are in its shot.
-- cfg=BUILDER_TRIP_PUSH_MAX=0: the worn pill's shells at the enemy push
-- its start back and flip the refusal to a send after a few seconds
-- (test_builder_trip_race.lua section 19 tests that); here the race alone is under test. The
-- enemy is held on its start square for the whole watch (it drifts out of
-- our tank's 29 x 29 view otherwise, and an unseen enemy is not raced).
--
-- PASS: no builder sent in the window, and the brain printed a
-- BUILDER_TRIP_RACE refuse line.
--
-- GATE: ticks=6000 bots=0 ai=yesfull gametype=open
-- GATE: print2=BUILDER_TRIP_RACE\s.*->\srefuse

BTR_WANT = "refuse"
-- cfg=TRIP_RACE_PROJECT_NAV=false (Andrew, 2026-12-17): since 26c7eae07 the
-- race counts the builder's walk back to the end of our tank's route. The
-- arena holds our tank on its square, so that route never happens and the
-- race sent him at 1/3 (route ending by the pill). This arena tests the
-- wall-end race alone, with the walk back to the tank where it stands.
BTR_TOKENS = "cfg=BUILDER_TRIP_PUSH_MAX=0;cfg=TRIP_RACE_PROJECT_NAV=false"

local P0, FOE = 0, 1
-- The first rule: start at step 5. Momentum has its own arenas (dossier_momentum_*).
local PINS = "cfg=TANK_COMBAT_ENABLED=false;cfg=PILL_REPOSITION_ENABLED=false;cfg=DOSSIER_MOMENTUM=0"
local FOE_PINS = "cfg=TEST_FORCE_GOAL=attack_pill:130:129;cfg=TANK_COMBAT_ENABLED=false;noblitz"
local T = { x = 130, y = 129 }                -- our worn pill: the trip target
local TANK = { x = T.x - 7, y = T.y }         -- our tank: a 7-tile walk
local FOE_AT = { x = 137, y = 124 }           -- behind the wall's east end
local WALL = { x0 = 110, x1 = 136, y = 125 }  -- 27 building squares
local WORN = 6                                -- the worn pill's armour
local WATCH = 4000                            -- 40 s of game time
local STOCKS = { armour = 40, shells = 0, trees = 40, mines = 0 }
local FOE_STOCKS = { armour = 40, shells = 40, trees = 0, mines = 0 }

local function opt(name, dflt)
  local v = rawget(_G, name)
  if v == nil then return dflt end
  return v
end
local WANT = opt("BTR_WANT", "refuse")

local frame = 0
local spawned = {}
local phase = "setup"
local A = { start = nil, pill = nil, hp0 = nil, hp = nil, out = nil, dead = nil, bstate = nil }

local function tokens()
  local t = PINS
  local extra = opt("BTR_TOKENS", "")
  if extra ~= "" then t = t .. ";" .. extra end
  return t
end

function on_choose_start(g, p) return 1 end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" then return false end
  return nil
end

-- Our tank stays on its square (speed modifier 1, put back if it leaves).
-- The enemy is put back on its square until the start, and here for the
-- whole watch too (HOLD_FOE): a drift east puts it out of our tank's view,
-- the race then has no enemy and sends.
local HOLD_FOE = true
local function hold(g, foe_too)
  local t0, tf = g.tank(P0), g.tank(FOE)
  if t0 and not t0.dead and (t0.mx ~= TANK.x or t0.my ~= TANK.y) then
    g.teleport(P0, TANK.x, TANK.y); g.set_speed(P0, 0)
  end
  if foe_too and tf and not tf.dead and (tf.mx ~= FOE_AT.x or tf.my ~= FOE_AT.y) then
    g.teleport(FOE, FOE_AT.x, FOE_AT.y); g.set_speed(FOE, 0)
  end
end

function on_tick(g, tick)
  frame = frame + 1
  if not spawned[P0] and frame >= 2 then
    spawned[P0] = true
    local u, err = g.spawn_bot{ slot = P0, name = "HELM0", team = 2, start = 1,
                                init = g.init_tokens(tokens()) }
    if u == nil then g.log("BTR spawn_bot(p0) failed: " .. tostring(err)) end
  end
  if not spawned[FOE] and frame >= 6 then
    spawned[FOE] = true
    local u, err = g.spawn_bot{ slot = FOE, name = "Foe", team = 1, start = 1,
                                init = g.init_tokens(FOE_PINS) }
    if u == nil then g.log("BTR spawn_bot(foe) failed: " .. tostring(err)) end
    g.log("BTR tokens " .. tokens() .. " foe " .. FOE_PINS .. " want=" .. WANT)
  end
  if frame <= 240 then g.set_team(P0, 2); g.set_team(FOE, 1) end
  local t0, tf = g.tank(P0), g.tank(FOE)
  if not t0 or not tf then return end

  if phase == "setup" then
    if frame == 60 then
      local ok = g.fill_rect(T.x - 30, T.y - 16, T.x + 30, T.y + 20, g.TERRAIN.grass)
      g.log("BTR field " .. tostring(ok))
    end
    if frame == 100 then
      local ok = g.fill_rect(WALL.x0, WALL.y, WALL.x1, WALL.y, g.TERRAIN.building)
      g.log("BTR wall " .. tostring(ok))
    end
    if frame >= 140 then hold(g, true) end
    if frame == 140 then
      g.teleport(P0, TANK.x, TANK.y, 64); g.set_boat(P0, false); g.set_speed(P0, 0)
      g.set_modifiers(P0, { speed = 1 })
      local ok, e = g.teleport(FOE, FOE_AT.x, FOE_AT.y, 192)
      g.set_boat(FOE, false); g.set_speed(FOE, 0)
      g.set_stocks(FOE, FOE_STOCKS)
      g.log("BTR foe teleport " .. tostring(ok) .. " " .. tostring(e))
    end
    if frame == 150 then
      local n, e = g.add_pill(T.x, T.y, P0, WORN)
      if not n then g.log("BTR add_pill target refused: " .. tostring(e)) end
      A.pill = n
    end
    if frame == 154 then
      g.set_stocks(P0, STOCKS)
      g.set_stocks(FOE, FOE_STOCKS)
      g.teleport(P0, TANK.x, TANK.y, 64); g.set_speed(P0, 0)
      g.teleport(FOE, FOE_AT.x, FOE_AT.y, 192); g.set_speed(FOE, 0)
      local q = A.pill and g.pill(A.pill)
      A.hp0 = q and q.armour or -1
      A.hp = A.hp0
      A.start = g.tick()
      g.log(string.format("BTR start tick %d pill #%s at (%d,%d) armour %d tank (%d,%d) foe (%d,%d) wall x %d-%d y %d",
        A.start, tostring(A.pill), T.x, T.y, A.hp0, TANK.x, TANK.y, FOE_AT.x, FOE_AT.y,
        WALL.x0, WALL.x1, WALL.y))
      phase = "run"
    end
    return
  end

  hold(g, HOLD_FOE)
  local q = A.pill and g.pill(A.pill)
  local hp = q and q.armour or -1
  if hp ~= A.hp then
    g.log(string.format("BTR armour tick %d %d -> %d", tick - A.start, A.hp, hp))
    A.hp = hp
  end
  local b = g.builder(P0)
  local bs = b and b.state or "none"
  if bs ~= A.bstate then
    g.log(string.format("BTR builder tick %d %s -> %s at (%s,%s)", tick - A.start, tostring(A.bstate), bs,
      tostring(b and b.mx), tostring(b and b.my)))
    A.bstate = bs
  end
  if bs ~= "in_tank" and bs ~= "dead" and bs ~= "none" and not A.out then A.out = tick - A.start end
  if bs == "dead" and not A.dead then
    A.dead = tick - A.start
    g.log(string.format("BTR builder dead tick %d", A.dead))
  end
  if (tick - A.start) % 500 == 0 then
    g.log(string.format("BTR state tick %d p0=(%d,%d) trees=%s foe=(%d,%d) armour=%d builder=%s",
      tick - A.start, t0.mx, t0.my, tostring(t0.trees), tf.mx, tf.my, hp, bs))
  end
  if tick >= A.start + WATCH then
    local s = string.format("armour %d -> %d, builder %s%s", A.hp0, A.hp,
      A.out and string.format("out at +%d", A.out) or "never out",
      A.dead and string.format(", dead at +%d", A.dead) or "")
    g.log("BTR_RESULT " .. WANT .. " " .. s)
    if WANT == "send" then
      verdict(A.out ~= nil, (A.out and "sent: " or "never sent: ") .. s)
    else
      verdict(A.out == nil, (A.out and "sent (want a refusal): " or "refused: ") .. s)
    end
  end
end
