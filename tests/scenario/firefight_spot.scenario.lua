-- GATE: ticks=2800 bots=0 ai=yesfull gametype=open
--
-- firefight_spot -- the emergency pill drop under enemy tank fire
-- (C.BUILDER_FIREFIGHT_SPOT, HELM on, MAST / KEEL off).
--
-- THE BUG. hvm1211 g06 bot2 (player 2), brain ticks 14944-15041: carrying a
-- pill, an enemy tank 6 squares south. The offensive build picked one spot,
-- (140,131), between our tank and the enemy. The send check refused it 97
-- ticks in a row (BUILDER_CERTAIN_DEATH shell_will_hit) and nothing tried
-- another square; the tank sat and lost 20 armour. Andrew: "it should have
-- reacted much faster ... at ~30 degrees off from directly behind the line
-- from enemy tank to our tank is usually pretty safe".
--
-- THE ARENA. tests/scenario/maps/firefight_spot.map (tests/generate_pt2_maps.py,
-- the open grass field 106..146). No base (the script takes it off), no
-- pill on the ground. Our HELM bot, seat 0, at (126,124) facing south,
-- carrying 2 pills, 40 armour, 40 shells, 20 trees. The enemy, seat 1
-- (tests/brains/shell_nearest_tank_hold.lua), at (125,129): g06's layout
-- (enemy 1 west, 5 south of our tank). The offensive build then picks the
-- guard spot (125,125) on the fire line, 2 squares from our tank, as g06
-- picked (140,131) from (141,130). The enemy stands still and shells the
-- nearest tank every 16 think frames: a hit every 18 to 20 brain ticks
-- (g06: every 16 to 24). It cannot die (can_die), so the fire goes on; it
-- gets its shells back every 5 s. The pills are given WARM = 150 game
-- ticks (1.5 s) after the enemy opens fire, so its shells are in the air
-- when the bot first wants to drop one (as in g06); our armour is set back
-- to 40 then. "The start" below is that moment.
--
-- Clock: game.tick() counts 100 a second; brain t is half the game tick.
--
-- PASS (test-only numbers):
--   * our builder leaves the tank within SEND_MAX = 100 game ticks (1 s)
--     of the start (at 7f727bdcb it sits 160 ticks and loses 25 armour,
--     refused on the guard spot), and
--   * a pill goes down in the WINDOW (15 s), and
--   * our builder is not killed in the WINDOW.
-- The log has each hit, the builder's first trip out, each pill placed
-- (square, bearing off "behind") and each builder death.
-- 2026-12-11.

local FOE_BRAIN = "../tests/brains/shell_nearest_tank_hold.lua"
local OUR, FOE = 0, 1
local US = { 126, 124 }
local THEM = { 125, 129 }
local SPAWN = { 126, 144 }
local WINDOW = 1500
local SEND_MAX = 100
local WARM = 150

local frame = 0
local phase = "spawn"
local spawned = {}
local pills = {}
local A = { start = nil, sent = nil, lost_sent = nil, first_hit = nil, hits = 0, lost = 0, lost_before = nil,
            placed = nil, placed_at = nil, lgm_died = nil, tank_died = nil }

local function rel(t) return t and A.start and tostring(t - A.start) or "-" end

function on_setup(g)
  for i = 1, g.num_bases() do
    if g.base(i) then g.remove_base(i) end
  end
  for i = 1, 2 do
    local n, code = g.add_pill(108 + i, 108, game.NEUTRAL, 15)
    if not n then g.log("FFS add_pill refused: " .. tostring(code)) end
    pills[i] = n
  end
end

function on_choose_start(g, p) return 1 end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" and n == FOE then return false end
  return nil
end

local function spawn(g, p)
  spawned[p] = true
  local t
  if p == OUR then
    t = { slot = OUR, name = "HELM0", team = 1 }
  else
    t = { slot = FOE, name = "Shooter", brain = FOE_BRAIN, team = 2 }
  end
  local u, err = g.spawn_bot(t)
  if u == nil then g.log("FFS spawn_bot(p" .. p .. ") failed: " .. tostring(err)) end
end

function on_tank_hit(victim, attacker, cause, amount, pill, scripted)
  if victim ~= OUR or not A.start then return end
  A.hits = A.hits + 1
  A.lost = A.lost + (amount or 0)
  if not A.first_hit then A.first_hit = game.tick() end
  game.log(string.format("FFS hit tick %d (+%s) by %s amount %d lost %d",
    game.tick(), rel(game.tick()), tostring(attacker), amount or 0, A.lost))
end

function on_pill_placed(g, n, p, armour, scripted)
  if scripted or p ~= OUR or not A.start then return end
  local pl = g.pill(n)
  local t = g.tank(OUR)
  local deg = -1
  if pl and t then
    -- Bearing of the pill from our tank, degrees off "behind" (the line
    -- enemy -> our tank, carried on).
    local bx, by = t.mx - THEM[1], t.my - THEM[2]
    local px, py = pl.x - t.mx, pl.y - t.my
    local a = math.atan2 and math.atan2(px, -py) or math.atan(px, -py)
    local b = math.atan2 and math.atan2(bx, -by) or math.atan(bx, -by)
    deg = math.abs(((a - b) * 180 / math.pi + 540) % 360 - 180)
  end
  g.log(string.format("FFS placed tick %d (+%s) pill %d at (%s,%s) tank (%s,%s) %.0f deg off behind",
    g.tick(), rel(g.tick()), n, tostring(pl and pl.x), tostring(pl and pl.y),
    tostring(t and t.mx), tostring(t and t.my), deg))
  if not A.placed then
    A.placed, A.placed_at, A.lost_before = g.tick(), pl and { pl.x, pl.y }, A.lost
  end
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if p ~= OUR or not A.start then return end
  g.log(string.format("FFS builder died tick %d (+%s) at (%s,%s) killer %s",
    g.tick(), rel(g.tick()), tostring(mx), tostring(my), tostring(killer)))
  if not A.lgm_died then A.lgm_died = g.tick() end
end

function on_tank_killed(g, p, killer, cause)
  if p ~= OUR or not A.start then return end
  g.log(string.format("FFS tank died tick %d (+%s) cause %s", g.tick(), rel(g.tick()), tostring(cause)))
  if not A.tank_died then A.tank_died = g.tick() end
end

local function result()
  return string.format("sent=%s lost_before_send=%s placed=%s at=%s lost_before=%s hits=%d lost=%d builder_died=%s tank_died=%s",
    rel(A.sent), tostring(A.lost_sent), rel(A.placed), A.placed_at and (A.placed_at[1] .. "," .. A.placed_at[2]) or "-",
    tostring(A.lost_before), A.hits, A.lost, rel(A.lgm_died), rel(A.tank_died))
end

function on_tick(g, tick)
  frame = frame + 1
  if not spawned[FOE] and frame >= 2 then spawn(g, FOE) end
  if not spawned[OUR] and frame >= 4 then spawn(g, OUR) end
  if not (g.tank(OUR) and g.tank(FOE)) then return end
  if phase == "spawn" then
    if frame < 60 then return end
    g.teleport(FOE, THEM[1], THEM[2], 0); g.set_speed(FOE, 0)
    g.set_stocks(FOE, { armour = 40, shells = 40 })
    g.teleport(OUR, US[1], US[2], 128); g.set_speed(OUR, 0)
    g.set_stocks(OUR, { armour = 40, shells = 40, mines = 0, trees = 20 })
    g.set_tile(SPAWN[1], SPAWN[2], g.TERRAIN.grass)
    A.warm = tick
    g.log(string.format("FFS warm tick %d frame %d us=(%d,%d) them=(%d,%d)",
      tick, frame, US[1], US[2], THEM[1], THEM[2]))
    phase = "warm"
    return
  end
  if phase == "warm" then
    -- The enemy has been shelling us for WARM ticks: shells are in the air
    -- when the pills arrive, as in g06.
    if tick - A.warm < WARM then return end
    for i = 1, 2 do
      local ok, e = g.give_pill(OUR, pills[i])
      if not ok then g.log("FFS give_pill refused: " .. tostring(e)) end
    end
    A.start = tick
    A.lost = 0
    local t0 = g.tank(OUR)
    g.set_stocks(OUR, { armour = 40 })
    g.log(string.format("FFS start tick %d (pills given; armour was %d) us=(%d,%d)",
      tick, t0.armour, t0.mx, t0.my))
    phase = "run"
    return
  end
  if phase ~= "run" then return end
  local rt = tick - A.start
  if not A.sent then
    local b = g.builder(OUR)
    if b and b.state ~= "in_tank" then
      A.sent, A.lost_sent = tick, A.lost
      g.log(string.format("FFS builder out tick %d (+%d) state %s job %s to (%d,%d)",
        tick, rt, b.state, tostring(b.job), b.mx, b.my))
    end
  end
  if rt > 0 and rt % 500 == 0 then
    g.set_stocks(FOE, { shells = 40 })
    local t0 = g.tank(OUR)
    g.log(string.format("FFS state +%d us=(%d,%d) a%d pills=%s", rt, t0.mx, t0.my,
      t0.armour, tostring(t0.pills)))
  end
  if rt >= WINDOW or A.tank_died then
    phase = "done"
    local s = result()
    g.log("FFS_RESULT " .. s)
    if not A.sent or A.sent - A.start > SEND_MAX then
      verdict(false, "builder not sent within " .. SEND_MAX .. " ticks; " .. s)
    elseif not A.placed then
      verdict(false, "no pill down in the window; " .. s)
    elseif A.lgm_died then
      verdict(false, "our builder was killed; " .. s)
    else
      verdict(true, s)
    end
  end
end
