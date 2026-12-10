-- trip_push_back -- our pill shoots the enemy: push-back lets the builder go.
--
-- THE FEATURE. C.BUILDER_TRIP_RACE (builder_keepout.lua, Andrew,
-- 2026-12-10; on in HELM, off in KEEL and MAST): the builder's trip (walk
-- out at the engine man speeds, the build, the walk back) is raced against
-- each visible enemy tank driving its A* path to the target. A trip tile is
-- danger when, at the builder's tick there, the enemy is within 7 tiles
-- with a clear shot. Send when danger tiles / trip tiles <= 0.50
-- (BUILDER_TRIP_RACE_MAX_DANGER). Our shells in flight that pass within 1
-- tile of the enemy push its start back by min(2, 0.5 x shells) tiles. It
-- replaces the old d_min / d_eff formula; the 6-tile keep-out and the
-- 11-tile leash stay.
--
-- THE CASE. One HELM bot (p0) and one enemy tank on tests/brains/idle.lua
-- (it cannot die). Open grass. Our pill at (130,128) has armour 6 of 15, so
-- the builder pool wants a top-up. Our tank is held 10 tiles west of it at
-- (120,128) (speed modifier 1, and put back on its square), so the walk is
-- 10 tiles out and 10 back. The enemy is held on its square (it is put
-- back when a shell knocks it off). The bot has 40 trees and 0 shells;
-- TANK_COMBAT_ENABLED=false and PILL_REPOSITION_ENABLED=false in all twins.
--
-- WHAT IS MEASURED (scenario side): the worn pill's armour (engine). A rise
-- in the WATCH window is a builder top-up, so a send. The brain's own
-- BUILDER_TRIP_RACE / BUILDER_TRIP_LIMIT lines (print2, GATE below) give
-- the reason.
--
-- Clock: game.tick() counts 100 a second (README, "The clock doubled").
-- WATCH = 4000 ticks = 40 s of game time after the setup.
--
-- THIS ARENA. No walls. The enemy is 14 tiles below the target. Our pill
-- F at (132,137), armour 15, shoots it (set to its fastest interval, 6
-- ticks). Each of F's shells in flight toward the enemy pushes its start
-- 0.5 tiles back along their direction (2 at 4+ shells). Measured with
-- the reach race (BUILDER_TRIP_RACE_REACH, 2026-12-10): brain t=151
-- refuse 4/7 = 0.57 (0 shells yet), t=201 push=2.0 (5 shells) 2/7 = 0.29
-- ok. (The enemy was 10 tiles below with F at (132,132) for the A* race;
-- there the reach race reads 6/7 and 5/7, so the push could not flip it.)
--
-- PASS: the pill is repaired in the window, and the brain printed a
-- BUILDER_TRIP_RACE ok line with a push. The _off twin (no push) refuses.
--
-- GATE: ticks=6000 bots=0 ai=yesfull gametype=open
-- GATE: print2=BUILDER_TRIP_RACE\s.*push=(0\.5|1\.0|1\.5|2\.0)\s.*->\sok

BTR_LAYOUT = "push"
BTR_WANT = "send"

local FOE_BRAIN = "../tests/brains/idle.lua"
local P0, FOE = 0, 1
local PINS = "cfg=TANK_COMBAT_ENABLED=false;cfg=PILL_REPOSITION_ENABLED=false"
local T = { x = 130, y = 128 }                -- our worn pill: the trip target
local TANK = { x = T.x - 10, y = T.y }        -- our tank: a 10-tile walk
local WORN, FULL = 6, 15                      -- the worn pill's armour
local WATCH = 4000                            -- 40 s of game time
local STOCKS = { armour = 40, shells = 0, trees = 40, mines = 0 }

local function opt(name, dflt)
  local v = rawget(_G, name)
  if v == nil then return dflt end
  return v
end

local LAYOUT = opt("BTR_LAYOUT", "walls")     -- walls | open | push
local WANT   = opt("BTR_WANT", "send")        -- send | refuse
-- The enemy: 8 tiles below the target (walls, open); 10 in push, where
-- our pill F shoots it from the north-east.
local FOE_AT = (LAYOUT == "push") and { x = T.x, y = T.y + 14 } or { x = T.x, y = T.y + 8 }
local F_AT   = { x = T.x + 2, y = T.y + 9 }   -- push: our firing pill

local frame = 0
local spawned = {}
local phase = "setup"
local A = { start = nil, pill = nil, fpill = nil, first_rise = nil, hp0 = nil, hp = nil }

local function tokens()
  local t = PINS
  local extra = opt("BTR_TOKENS", "")
  if extra ~= "" then t = t .. ";" .. extra end
  return t
end

function on_choose_start(g, p) return 1 end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" and n == FOE then return false end
  return nil
end

-- Hold the tanks still: our tank at TANK (speed modifier 1, and put back
-- on its square if it leaves it), the foe on its square (put back after a
-- shell knocks it off).
local function hold(g)
  local t0, tf = g.tank(P0), g.tank(FOE)
  if t0 and not t0.dead and (t0.mx ~= TANK.x or t0.my ~= TANK.y) then
    g.teleport(P0, TANK.x, TANK.y); g.set_speed(P0, 0)
  end
  if tf and not tf.dead and (tf.mx ~= FOE_AT.x or tf.my ~= FOE_AT.y) then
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
    local u, err = g.spawn_bot{ slot = FOE, name = "Foe", brain = FOE_BRAIN, team = 1, start = 1 }
    if u == nil then g.log("BTR spawn_bot(foe) failed: " .. tostring(err)) end
    g.log("BTR tokens " .. tokens() .. " layout=" .. LAYOUT .. " want=" .. WANT)
  end
  if frame <= 240 then g.set_team(P0, 2); g.set_team(FOE, 1) end
  local t0, tf = g.tank(P0), g.tank(FOE)
  if not t0 or not tf then return end

  if phase == "setup" then
    if frame == 60 then
      local ok = g.fill_rect(T.x - 30, T.y - 16, T.x + 30, T.y + 20, g.TERRAIN.grass)
      g.log("BTR field " .. tostring(ok))
    end
    if frame == 100 and LAYOUT == "walls" then
      -- One wall row 3 below the target, from 25 west to 15 east of it:
      -- the enemy has no shot over it and drives round its east end.
      local ok = g.fill_rect(T.x - 25, T.y + 3, T.x + 15, T.y + 3, g.TERRAIN.building)
      g.log("BTR wall " .. tostring(ok))
    end
    if frame == 140 then
      g.teleport(P0, TANK.x, TANK.y, 64); g.set_boat(P0, false); g.set_speed(P0, 0)
      g.set_modifiers(P0, { speed = 1 })
      local ok, e = g.teleport(FOE, FOE_AT.x, FOE_AT.y, 0)
      g.set_boat(FOE, false); g.set_speed(FOE, 0)
      g.log("BTR foe teleport " .. tostring(ok) .. " " .. tostring(e))
    end
    if frame == 150 then
      local n, e = g.add_pill(T.x, T.y, P0, WORN)
      if not n then g.log("BTR add_pill target refused: " .. tostring(e)) end
      A.pill = n
      if LAYOUT == "push" then
        local f, fe = g.add_pill(F_AT.x, F_AT.y, P0, FULL)
        if not f then g.log("BTR add_pill F refused: " .. tostring(fe)) end
        A.fpill = f
      end
    end
    if frame == 154 then
      g.set_stocks(P0, STOCKS)
      g.teleport(P0, TANK.x, TANK.y, 64); g.set_speed(P0, 0)
      local q = A.pill and g.pill(A.pill)
      A.hp0 = q and q.armour or -1
      A.hp = A.hp0
      A.start = g.tick()
      g.log(string.format("BTR start tick %d pill #%s at (%d,%d) armour %d tank (%d,%d) foe (%d,%d)%s",
        A.start, tostring(A.pill), T.x, T.y, A.hp0, TANK.x, TANK.y, FOE_AT.x, FOE_AT.y,
        A.fpill and string.format(" F #%d at (%d,%d)", A.fpill, F_AT.x, F_AT.y) or ""))
      phase = "run"
    end
    return
  end

  hold(g)
  -- F fires at its fastest, so 4+ of its shells are in flight at a time.
  if A.fpill and frame % 25 == 0 then g.set_pill_speed(A.fpill, 6) end
  local q = A.pill and g.pill(A.pill)
  local hp = q and q.armour or -1
  if hp ~= A.hp then
    g.log(string.format("BTR armour tick %d %d -> %d", tick - A.start, A.hp, hp))
    if hp > A.hp and not A.first_rise then A.first_rise = tick - A.start end
    A.hp = hp
  end
  if (tick - A.start) % 1000 == 0 then
    g.log(string.format("BTR state tick %d p0=(%d,%d) trees=%s foe=(%d,%d) armour=%d",
      tick - A.start, t0.mx, t0.my, tostring(t0.trees), tf.mx, tf.my, hp))
  end
  if tick >= A.start + WATCH then
    local s = string.format("armour %d -> %d%s", A.hp0, A.hp,
      A.first_rise and string.format(" first rise at +%d", A.first_rise) or " no rise")
    g.log("BTR_RESULT " .. WANT .. " " .. s)
    if WANT == "send" then
      verdict(A.first_rise ~= nil, (A.first_rise and "repaired: " or "never repaired: ") .. s)
    else
      verdict(A.first_rise == nil, (A.first_rise and "repaired (want a refusal): " or "refused: ") .. s)
    end
  end
end
