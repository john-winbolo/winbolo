-- long_send_repair_behind -- a big team with few pills: not sent.
--
-- THE FEATURE. C.LONG_SEND (brains/GoalHunter/long_send.lua, Andrew,
-- 2026-12-28; on in HELM): the more allied bots there are, the more danger
-- a bot accepts for its builder. 2 allies or fewer = no change, 8 or more = the
-- trip race refuses nothing, straight line between. The team's pill share
-- (ours / ours + enemy's) scales it: nothing at 40% or less, all at 80%.
--
-- THE CASE. Open grass. Our HELM bot stands still at (120,128) with 40 trees
-- and no shells; our worn pill 10 tiles east wants a repair, a 10-tile walk.
-- An idle enemy tank stands 8 tiles below the pill. The race finds danger
-- over 0.50, so by the plain rule nobody goes. The allies stand far off and
-- only talk (tests/brains/ally_talker.lua).
--
-- THIS ARENA: the knob is on, 8 allies, but the enemy has 3 pills to our 1
-- (25%), far off in the south-east.
-- PASS: the builder never leaves the tank.
-- GATE: ticks=4600 bots=0 ai=yesfull gametype=open seed=2
-- GATE: print2=BUILDER_TRIP_RACE\s.*max=0\.50\sland=M40\senemy=p1\s.*->\srefuse

local S = {
  foe = { x = 130, y = 136 }, foe_dir = 0, moat = nil, allies = 8,
  foe_pills = { { x = 156, y = 148 }, { x = 158, y = 148 }, { x = 160, y = 148 } },
  foe_brain = "../tests/brains/idle.lua",
  pills = { { x = 130, y = 128 } },
  watch = 3000,   -- ticks, 100 a second
  tokens = "cfg=LONG_SEND=true",
  want = "not sent",
  pass = function(walks, deaths, home, sent) return walks == 0 end,
}
local P0, FOE = 0, 1
-- The first rule: start at step 5. Momentum has its own arenas (dossier_momentum_*).
local PINS = "cfg=TANK_COMBAT_ENABLED=false;cfg=PILL_REPOSITION_ENABLED=false;cfg=DOSSIER_MOMENTUM=0"
local TANK = { x = 120, y = 128 }             -- our tank, held still
local WORN = 6                                -- a worn pill's armour (15 = full)
local STOCKS = { armour = 40, shells = 0, trees = 40, mines = 0 }
local FOE_AT, PILLS, WATCH = S.foe, S.pills, S.watch

local frame, phase, start = 0, "setup", nil
local spawned, ids = {}, {}
local out, n_out, n_dead, n_home, sent_to = false, 0, 0, 0, {}

local function say(f, ...) game.log("LSR " .. string.format(f, ...)) end

function on_choose_start(g, p) return 1 end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" then return false end
  return nil
end

-- The pill's shells fly on past the foe: a hit would push him off his square.
function can_hit(attacker, kind, n, pill)
  if kind == "tank" and n == FOE then return false end
  return nil
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if p ~= P0 or phase ~= "run" then return end
  n_dead = n_dead + 1
  say("tick %d builder died at (%d,%d) killer %s", g.tick() - start, mx, my, tostring(killer))
  g.builder_parachute(P0, TANK.x, TANK.y, 4)
  out = false
end

local function home_tanks(g, foe_too)
  local t0, tf = g.tank(P0), g.tank(FOE)
  if t0 and not t0.dead and (t0.mx ~= TANK.x or t0.my ~= TANK.y) then
    g.teleport(P0, TANK.x, TANK.y); g.set_speed(P0, 0)
  end
  if foe_too and tf and not tf.dead and (tf.mx ~= FOE_AT.x or tf.my ~= FOE_AT.y) then
    g.teleport(FOE, FOE_AT.x, FOE_AT.y, S.foe_dir); g.set_speed(FOE, 0)
  end
end

local function finish(g)
  local s = string.format("walks=%d deaths=%d home=%d", n_out, n_dead, n_home)
  for i = 1, #PILLS do s = s .. string.format(" pill%d=%d", i, sent_to[i] or 0) end
  local ok = S.pass(n_out, n_dead, n_home, sent_to)
  verdict(ok, s .. " (" .. S.want .. ")")
end

function on_tick(g, tick)
  frame = frame + 1
  if not spawned[P0] and frame >= 2 then
    spawned[P0] = true
    local u, err = g.spawn_bot{ slot = P0, name = "HELM0", team = 2, start = 1,
                                init = g.init_tokens(PINS .. ";" .. S.tokens) }
    if u == nil then say("spawn_bot(p0) failed: %s", tostring(err)) end
  end
  if not spawned[FOE] and frame >= 6 then
    spawned[FOE] = true
    local u, err = g.spawn_bot{ slot = FOE, name = "Foe", brain = S.foe_brain, team = 1, start = 1 }
    if u == nil then say("spawn_bot(foe) failed: %s", tostring(err)) end
  end
  -- The team-mates stand far off in the west and only talk.
  for i = 1, S.allies do
    local p = 1 + i
    if not spawned[p] and frame >= 6 + 4 * i then
      spawned[p] = true
      local u, err = g.spawn_bot{ slot = p, name = "Ally" .. i, brain = i <= (S.no_builder or 0) and "../tests/brains/ally_talker_nol.lua" or "../tests/brains/ally_talker.lua", team = 2, start = 1 }
      if u == nil then say("spawn_bot(ally %d) failed: %s", i, tostring(err)) end
    end
  end
  if frame <= 240 then
    g.set_team(P0, 2); g.set_team(FOE, 1)
    for i = 1, S.allies do g.set_team(1 + i, 2) end
  end
  for p = 0, 1 + S.allies do if not g.tank(p) then return end end

  if phase == "setup" then
    if frame == 60 then
      g.fill_rect(TANK.x - 20, TANK.y - 20, TANK.x + 40, TANK.y + 24, g.TERRAIN.grass)
    end
    if frame == 100 and S.moat then
      -- Deep sea round the foe: he can shoot over it but not drive.
      local r = S.moat
      g.fill_rect(FOE_AT.x - r, FOE_AT.y - r, FOE_AT.x + r, FOE_AT.y + r, g.TERRAIN.deep_sea)
      g.fill_rect(FOE_AT.x, FOE_AT.y, FOE_AT.x, FOE_AT.y, g.TERRAIN.grass)
    end
    if frame == 140 then
      g.teleport(P0, TANK.x, TANK.y, 64); g.set_boat(P0, false); g.set_speed(P0, 0)
      g.set_modifiers(P0, { speed = 1 })
      for i = 1, S.allies do g.teleport(1 + i, TANK.x - 18, TANK.y - 14 + 3 * i, 0); g.set_boat(1 + i, false) end
      g.teleport(FOE, FOE_AT.x, FOE_AT.y, S.foe_dir); g.set_boat(FOE, false); g.set_speed(FOE, 0)
    end
    if frame == 150 then
      for i, p in ipairs(PILLS) do
        local n, e = g.add_pill(p.x, p.y, P0, WORN)
        if not n then say("add_pill %d refused: %s", i, tostring(e)) end
        ids[i] = n
      end
      for i, p in ipairs(S.foe_pills or {}) do
        local n, e = g.add_pill(p.x, p.y, FOE, 15)
        if not n then say("add_pill foe %d refused: %s", i, tostring(e)) end
      end
    end
    if frame == 154 then
      g.set_stocks(P0, STOCKS)
      start = g.tick()
      phase = "run"
      say("start tick %d foe (%d,%d) %s", start, FOE_AT.x, FOE_AT.y, S.tokens)
    end
    return
  end
  if phase ~= "run" then return end

  local b = g.builder(P0)
  local isout = b and (b.state == "going" or b.state == "returning") or false
  if isout and not out then
    n_out = n_out + 1
    say("tick %d walk %d starts", tick - start, n_out)
  elseif out and not isout and b and b.state == "in_tank" then
    n_home = n_home + 1
    say("tick %d home", tick - start)
  end
  out = isout
  home_tanks(g, S.foe_brain:find("idle") or not isout)
  -- A repaired pill counts as a send to it; it is worn again at once, and
  -- the bot's trees and the foe's shells are kept full. S.once: after that
  -- many repairs pill 1 stays whole, so only pill 2 is left to repair.
  for i, n in pairs(ids) do
    local q = g.pill(n)
    if q and q.armour > WORN and not (S.once and i == 1 and (sent_to[1] or 0) >= S.once) then
      sent_to[i] = (sent_to[i] or 0) + 1
      say("tick %d pill%d repaired", tick - start, i)
    end
    if q and q.armour ~= WORN and not (S.once and i == 1 and (sent_to[1] or 0) >= S.once) then g.set_pill_armour(n, WORN) end
  end
  if (tick - start) % 200 == 0 then
    g.set_stocks(P0, STOCKS)
    g.set_stocks(FOE, { armour = 40, shells = 40, trees = 0, mines = 0 })
  end
  if tick >= start + WATCH then phase = "done"; finish(g) end
end
