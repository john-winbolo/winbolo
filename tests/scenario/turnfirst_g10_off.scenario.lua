-- turnfirst_g10_off -- FAST_APPROACH_TURN_FIRST false (as MAST and KEEL).
-- REFIT video pair turnfirst_g10_off / turnfirst_g10_on for the
-- fast-approach change of 2026-12-13 (Andrew's hvm8 g10 report):
--   FAST_APPROACH_TURN_FIRST: in every FAST_APPROACH branch (the attack_pill
--     `approach` substate's predict_stop throttle and in_range_position's
--     copy), while the heading error to the move target is over
--     FAST_APPROACH_TURN_FIRST_DEG (32 direction units, 45 deg), the tank
--     does not press KEY_FASTER. It brakes and turns, so it turns near where
--     it is. Inside the limit the predict_stop throttle runs as before.
--
-- THE CASE, hvm8 g10 (Oil Rig), bot p1 (HELM), brain t=2640-2926, debug
-- session 20261213_172238_1_hvm8_g10_oil_HELM_L_part1of12:
--   p1 shoots neutral pill #2 (128,113) from its standoff (121.1,112.9),
--   7.4 tiles out, down to 1 armour, then swerves out to 9.4 tiles: at
--   t=2750 it is at (119.1,112.8), dir 140 (facing south-south-west, away
--   from the pill to the east), speed 44 (11 engine), armour 5, 11 shells.
--   It goes plan_position -> approach. The FAST_APPROACH throttle holds
--   KEY_FASTER while it turns, so it drives one wide loop south at speed
--   36-60, comes in from the south facing north, and turns ~100 direction
--   units on the spot inside pill range. The pill hits it to 0 armour at
--   t=2870; it dies at t=2926 without firing again.
--
-- THE MAP, maps/turnfirst_g10_off.map (tests/generate_turnfirst_g10_map.py):
-- the Oil Rig squares round #2 at g10 engine tick 5500 on open grass, no
-- pills or bases in the file.
--
-- THE STATE, set by this script: one neutral pill on (128,113), taken down
-- 4 -> 3 -> 2 -> 1 in the first 0.12 s so it is angry (see THE ANGER), then
-- held at 1 until p1 first comes within 8.5 squares, as in g10 where it had
-- just been shot down. p1 (GoalHunter, the brain under test) put on (119,112)
-- at engine speed 11, armour 5, 11 shells, 0 mines, 16 trees. The pill is
-- 9.1 squares east, out of its range (pillbox.h PILLBOX_FIRE_DISTANCE 8.375).
--
-- THE FACING. p1 faces 0 (north), not g10's 140. A fresh brain facing 140
-- picks the standoff (121,116), whose approach spot lies straight ahead, so
-- there is nothing to turn. Facing north it picks g10's own standoff
-- (121,112) and approach spot (118.9,112.7), behind it (heading error 92):
-- the same turn g10 had to make after its swerve.
--
-- NOT COPIED: what the brain remembers (it starts fresh, so no swerve
-- state); the other 15 pills, the bases and the other three tanks; the
-- place inside the square (teleport centres the tank).
--
-- RESULT (logged, TF_RESULT): when p1 first comes inside the pill's range,
-- its nearest distance to the pill, hits taken, death and the pill's death.
-- The approach decisions are print2 lines in the debug session
-- (FAST_APPROACH_TURN_FIRST on/off); a scenario cannot see them.
-- PASS = within WINDOW p1 never comes inside the pill's range and is alive.
-- Off (2.2.1): the tank holds KEY_FASTER while it turns, loops east and is
-- inside range at about +170. On: it brakes, turns where it is, and waits
-- for its wall shield at 8.6 squares.
--
-- Clock: game.tick() counts 100 a second (README, "The clock doubled").
--
-- GATE: ticks=2000 bots=0 ai=yesfull gametype=open
-- GATE: print2_not=FAST_APPROACH_TURN_FIRST
-- GATE: skip=video arena (knob on/off pair), not a gate test; run alone with --only turnfirst_g10_off --run-skipped

local WINDOW = 900                         -- 9 s from the start
local RANGE = 8.375                        -- pillbox.h PILLBOX_FIRE_DISTANCE, squares
local TOKENS = "cfg=FAST_APPROACH_TURN_FIRST=false"   -- p1 init tokens (knob)
local ME = 1
local PILL = { 128, 113 }
-- THE ANGER. In g10 p1 had just shot #2 down to 1, and a pill that is hit
-- gets angry (world.lua PILL_ANGER_BUMP). A calm 1-armour pill is a free
-- kill (attack.lua kill_hardline: drive at it, no standoff), so without the
-- anger the bot never takes the approach under test. The pill goes on at 4
-- and the script takes it down 4 -> 3 -> 2 -> 1 while p1 watches (anger 1.0,
-- over ATTACK_RUSH_MAX_ANGER 0.34). The engine pill gets angry the same way
-- a shot pill does: each drop halves the ticks between its shots (pillbox.h
-- PILLBOX_ATTACK_NORMAL 100, PILLBOX_ANGRY_DIVISOR 2), 100 -> 50 -> 25 -> 12.
local DROPS = {                                -- engine ticks after the start
  [4] = { armour = 3, speed = 50 }, [8] = { armour = 2, speed = 25 }, [12] = { armour = 1, speed = 12 } }
local TANK = { x = 119, y = 112, dir = 0, speed = 11, armour = 5, shells = 11, mines = 0, trees = 16 }

local frame = 0
local phase = "setup"
local A = { start = nil, pill = nil, pill_dead = nil, hits = {}, dead = nil, shot = false, next_trace = 0,
            in_range = nil, near = 99 }

function on_choose_start(g, p) return 1 end

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

-- The prelude does not wrap on_tank_hit, so it gets no game argument.
function on_tank_hit(victim, attacker, cause, amount, pill, scripted)
  local g = game
  if phase ~= "run" or victim ~= ME then return end
  local t = g.tank(ME)
  A.hits[#A.hits + 1] = string.format("+%d(-%d)", g.tick() - A.start, amount)
  g.log(string.format("TF p1 hit tick %d (+%s) by pill %s amount %d armour now %s at (%s,%s)",
    g.tick(), rel(g.tick()), tostring(pill), amount, tostring(t and t.armour),
    tostring(t and t.mx), tostring(t and t.my)))
end

function on_tank_killed(g, p, killer, cause)
  if phase ~= "run" or p ~= ME then return end
  A.dead = g.tick() - A.start
  g.log(string.format("TF p1 killed tick %d (+%s) killer=%s cause=%s", g.tick(), rel(g.tick()),
    tostring(killer), tostring(cause)))
end

function on_pill_killed(g, n, by, scripted)
  if phase ~= "run" or n ~= A.pill or A.pill_dead then return end
  A.pill_dead = g.tick() - A.start
  g.log(string.format("TF pill dead tick %d (+%s) by p%s", g.tick(), rel(g.tick()), tostring(by)))
end

function on_tick(g, tick)
  frame = frame + 1
  if phase == "setup" then
    if frame == 2 then
      local n, code = g.add_pill(PILL[1], PILL[2], game.NEUTRAL, 4)
      if not n then g.log("TF add_pill refused: " .. tostring(code)) end
      A.pill = n
      local u, err = g.spawn_bot{ slot = ME, name = "HELM1", team = 1, start = 1, init = g.init_tokens(TOKENS) }
      if u == nil then g.log("TF spawn_bot failed: " .. tostring(err)) end
      phase = "wait_me"
    end
    return
  end
  local me = g.tank(ME)
  if not me then return end
  if phase == "wait_me" then
    g.teleport(ME, TANK.x, TANK.y, TANK.dir)
    g.set_boat(ME, false)
    g.set_stocks(ME, { armour = TANK.armour, shells = TANK.shells, mines = TANK.mines, trees = TANK.trees })
    g.set_speed(ME, TANK.speed)
    A.start = g.tick()
    g.log(string.format("TF start tick %d frame %d pill %s at (%d,%d) a4 p1=(%d,%d) dir %d speed %d armour %d tokens=%q",
      A.start, frame, tostring(A.pill), PILL[1], PILL[2], TANK.x, TANK.y, TANK.dir, TANK.speed, TANK.armour, TOKENS))
    phase = "run"
    return
  end

  local rt = tick - A.start
  local pl = A.pill and g.pill(A.pill)
  local d = math.sqrt((me.wx / 256 - PILL[1] - 0.5) ^ 2 + (me.wy / 256 - PILL[2] - 0.5) ^ 2)
  -- Hold the pill at 1 armour (it heals) until p1 first comes within 8.5
  -- squares (the pill's range is 8), so the shot that matters is at 1.
  if d <= 8.5 then A.shot = true end
  if d < A.near then A.near = d end
  if d < RANGE and not A.in_range then
    A.in_range = rt
    g.log(string.format("TF p1 in pill range tick %d (+%d) at (%.1f,%.1f) dist %.2f dir %d",
      tick, rt, me.wx / 256, me.wy / 256, d, me.dir))
  end
  local drop = DROPS[rt]
  if drop then
    g.set_pill_armour(A.pill, drop.armour)
    g.set_pill_speed(A.pill, drop.speed)
    g.log(string.format("TF pill shot down tick %d (+%d) to armour %d, %d ticks between shots (scripted hit)",
      tick, rt, drop.armour, drop.speed))
  elseif rt > 12 and pl and not A.shot and pl.armour > 1 then
    g.set_pill_armour(A.pill, 1)
  end
  if rt >= A.next_trace then
    A.next_trace = A.next_trace + 50
    g.log(string.format("TF state +%d p1=(%.1f,%.1f) dir %d armour %d shells %d dist %.1f pill a%s",
      rt, me.wx / 256, me.wy / 256, me.dir, me.armour, me.shells, d, tostring(pl and pl.armour)))
  end
  if A.dead or rt >= WINDOW then
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("in_range=%s nearest=%.2f p1_dead=%s hits=[%s] pill_dead=%s tokens=%q",
    A.in_range and ("+" .. A.in_range) or "no", A.near, A.dead and ("+" .. A.dead) or "no",
    table.concat(A.hits, ","), A.pill_dead and ("+" .. A.pill_dead) or "no", TOKENS)
  g.log("TF_RESULT " .. s)
  if A.dead then return false, "p1 died; " .. s end
  if A.in_range then return false, "p1 came inside the pill's range; " .. s end
  return true, s
end
