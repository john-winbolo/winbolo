-- dossier_share_dead_off -- the ally's tank was dead, so it never heard: sent.
--
-- THE BUG (hvm29 r01_g22_oil, tick 16,091). HELM's first bot saw an enemy kill
-- its builder and told its ally, once. The ally's tank was dead at that moment.
-- A bot with a dead tank ends its think before it reads the chat, so the ally
-- never counted the kill and stayed at step 2.2 instead of 5.
-- C.DOSSIER_SHARE_DEAD (brains/GoalHunter/dossier.lua, M.rx_dead) reads the
-- allies' dossier messages, and only those, while the tank is dead.
--
-- THE CASE. dossier_share_on, but the ally's tank is killed when the first
-- bot's builder walks out, so it is dead when the enemy shoots that builder.
-- Only after it is back does it get trees and its worn pill.
--
-- THIS ARENA: the knob is off.
-- PASS: one death, with the ally's tank dead at that moment; the second builder
-- is sent.
-- GATE: ticks=6000 bots=0 ai=yesfull gametype=open seed=2
-- GATE: print2=DOSSIER\st=\d+\senemy=p1\sstep\s5\.00\s->\s7\.00\sn=2\swhy=shot_builder
-- GATE: print2_not=why=shot_builder\sfrom=p0

local a_walks, a_out = 0, false
local a_killed, a_dead_then = false, false   -- the ally's tank: killed; dead when the builder died
local S = {
  foe = { x = 131, y = 134 }, foe_dir = 0, moat = 3,
  foe_brain = "../tests/brains/snipe_builder.lua",
  pills = { { x = 130, y = 128 } },
  watch = 5000,   -- ticks, 100 a second
  tokens = "cfg=DOSSIER_SHARE=true;cfg=DOSSIER_SHARE_DEAD=false",
  want = "dead, never heard: sent",
  pass = function(walks, deaths, home, sent) return deaths == 1 and a_dead_then and a_walks > 0 end,
}
local P0, FOE, ALLY = 0, 1, 2
local ALLY_TANK, ALLY_PILL = { x = 120, y = 140 }, { x = 130, y = 140 }
local ally_pill
-- The first rule: start at step 5, drift after 2 minutes. Momentum has its own arenas (dossier_momentum_*).
local PINS = "cfg=TANK_COMBAT_ENABLED=false;cfg=PILL_REPOSITION_ENABLED=false;cfg=DOSSIER_MOMENTUM=0;cfg=DOSSIER_DECAY_TICKS=6000"
local TANK = { x = 120, y = 128 }             -- our tank, held still
local WORN = 6                                -- a worn pill's armour (15 = full)
local STOCKS = { armour = 40, shells = 0, trees = 40, mines = 0 }
local FOE_AT, PILLS, WATCH = S.foe, S.pills, S.watch

local died_at
local frame, phase, start = 0, "setup", nil
local spawned, ids = {}, {}
local out, n_out, n_dead, n_home, sent_to = false, 0, 0, 0, {}

local function say(f, ...) game.log("DOS " .. string.format(f, ...)) end

function on_choose_start(g, p) return 1 end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" then return n == ALLY and a_killed end
  return nil
end

-- The pill's shells fly on past the foe: a hit would push him off his square.
function can_hit(attacker, kind, n, pill)
  if kind == "tank" and n == FOE then return false end
  return nil
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if p == ALLY then g.builder_parachute(ALLY, ALLY_TANK.x, ALLY_TANK.y, 4); return end
  if p ~= P0 or phase ~= "run" then return end
  n_dead = n_dead + 1
  local ta = g.tank(ALLY)
  a_dead_then = ta == nil or ta.dead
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
  local s = string.format("walks=%d deaths=%d home=%d ally_walks=%d ally_dead_then=%s", n_out, n_dead, n_home, a_walks, tostring(a_dead_then))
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
  if not spawned[ALLY] and frame >= 4 then
    spawned[ALLY] = true
    local u, err = g.spawn_bot{ slot = ALLY, name = "HELM2", team = 2, start = 1,
                                init = g.init_tokens(PINS .. ";" .. S.tokens) }
    if u == nil then say("spawn_bot(ally) failed: %s", tostring(err)) end
  end
  if frame <= 240 then g.set_team(P0, 2); g.set_team(ALLY, 2); g.set_team(FOE, 1) end
  if not g.tank(P0) or not g.tank(FOE) or not g.tank(ALLY) then return end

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
      g.teleport(ALLY, ALLY_TANK.x, ALLY_TANK.y, 64); g.set_boat(ALLY, false); g.set_speed(ALLY, 0)
      g.set_modifiers(ALLY, { speed = 1 })
      g.teleport(FOE, FOE_AT.x, FOE_AT.y, S.foe_dir); g.set_boat(FOE, false); g.set_speed(FOE, 0)
    end
    if frame == 150 then
      for i, p in ipairs(PILLS) do
        local n, e = g.add_pill(p.x, p.y, P0, WORN)
        if not n then say("add_pill %d refused: %s", i, tostring(e)) end
        ids[i] = n
      end
    end
    if frame == 154 then
      g.set_stocks(P0, STOCKS)
      g.set_stocks(ALLY, { armour = 40, shells = 0, trees = 0, mines = 0 })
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
    if not a_killed then a_killed = true; g.kill_tank(ALLY); say("tick %d ally tank killed", tick - start) end
  elseif out and not isout and b and b.state == "in_tank" then
    n_home = n_home + 1
    say("tick %d home", tick - start)
  end
  out = isout
  -- Our first builder dead: 5 s later it is the ally's turn. He has the trees
  -- and a worn pill of his own, just as far from the same enemy.
  if n_dead >= 1 and not died_at then died_at = tick end
  if died_at and not ally_pill and tick >= died_at + 500 and g.tank(ALLY) and not g.tank(ALLY).dead then
    ally_pill = g.add_pill(ALLY_PILL.x, ALLY_PILL.y, ALLY, WORN)
    g.set_stocks(ALLY, STOCKS)
    say("tick %d the ally's turn", tick - start)
  end
  local ta = g.tank(ALLY)
  if ta and not ta.dead and (ta.mx ~= ALLY_TANK.x or ta.my ~= ALLY_TANK.y) then
    g.teleport(ALLY, ALLY_TANK.x, ALLY_TANK.y); g.set_speed(ALLY, 0)
  end
  local ab = g.builder(ALLY)
  local ao = ab and (ab.state == "going" or ab.state == "returning") or false
  if ao and not a_out and ally_pill then a_walks = a_walks + 1; say("tick %d ally walk %d starts", tick - start, a_walks) end
  a_out = ao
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
    g.set_stocks(P0, died_at and { armour = 40, shells = 0, trees = 0, mines = 0 } or STOCKS)
    g.set_stocks(ALLY, ally_pill and STOCKS or { armour = 40, shells = 0, trees = 0, mines = 0 })
    g.set_stocks(FOE, { armour = 40, shells = 40, trees = 0, mines = 0 })
  end
  if tick >= start + WATCH then phase = "done"; finish(g) end
end
