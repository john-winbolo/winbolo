-- GATE: ticks=9000 bots=0 ai=yesfull gametype=open
-- GATE: skip=video arena (knob on/off pair), not a gate test; run alone with --only ex7_pick_2_1_off --run-skipped
--
-- ex7_pick_2_1_off -- BASE_SHIELD_PICK_ORDER video arena (Dec 11). v2 off, PICK_ORDER off: old pick diagonal (1,1).
--
-- Map: a copy of ex2_bss_on.map (open grass 92..160, our base at (102,131),
-- a one-square spawn pond at (112,134), filled with grass once the tank has
-- driven off). The script puts down one neutral pill (15 armour) at offset
-- (2,1) from the pad, no forest, and the tank's stocks: 15 armour,
-- 2 shells (so it goes to refuel), 20 trees (2+ walls, no harvest), 0 mines.
-- The base is kept full and gives 1 armour a give, so the refuel is long.
--
-- Counted: walls the builder puts on the 8 pad ring squares (on_built
-- "building"), the first one, and the tank's spot on the pad (world units,
-- sampled while a ring wall stands). The pick itself is in the brain log
-- (BASE_SHIELD_CLOSE / BASE_SHIELD_CLOSE_PARK / BASE_SHIELD_ANY_GOAL /
-- BSV2 lines).
-- PASS: the first ring wall is at the expected offset (when one is set).

local TOKENS = "cfg=BASE_SHIELD_V2_PLAN=false;cfg=BASE_SHIELD_PICK_ORDER=false"
local p0 = 0
local PAD = { 102, 131 }
local OFF = { 2, 1 }
local PILL = { PAD[1] + OFF[1], PAD[2] + OFF[2] }
local EXPECT = { 1, 1 }
local SPAWN = { 112, 134 }
local ARMOUR0, SHELLS0, TREES = 15, 2, 20

local A = { pill_n = nil, stocked = false, filled = false, next_stock = 300, flip = 0,
            walls = {}, first = nil, arrive = nil, parked = 0, hits_pad = 0, hits = 0,
            lgm_dead = 0, tank_dead = 0, last_spot = nil, spot_n = 0 }

function on_setup(g)
  g.set_rule("base_armour_give", 1)
  local n, code = g.add_pill(PILL[1], PILL[2], game.NEUTRAL, 15)
  if not n then g.log("EX7 add_pill refused: " .. tostring(code)) end
  A.pill_n = n
  for i = 1, g.num_bases() do
    if g.base(i) then
      g.set_base_owner(i, p0)
      g.set_base_stock(i, 90, 90, 90)
    end
  end
  local t = { slot = p0, name = "HELM", team = 0 }
  if TOKENS ~= "" then t.init = g.init_tokens(TOKENS) end
  g.spawn_bot(t)
  g.log(string.format("EX7 %s pad=(%d,%d) pill#%s=(%d,%d) off=(%d,%d) tokens=%s expect=%s",
    GATE_NAME or "?", PAD[1], PAD[2], tostring(n), PILL[1], PILL[2], OFF[1], OFF[2],
    TOKENS == "" and "-" or TOKENS,
    EXPECT and string.format("(%d,%d)", EXPECT[1], EXPECT[2]) or "none"))
end

local function ring(x, y)
  return not (x == PAD[1] and y == PAD[2]) and math.abs(x - PAD[1]) <= 1 and math.abs(y - PAD[2]) <= 1
end

function on_built(g, p, action, x, y, scripted)
  if p ~= p0 or scripted then return end
  local t = g.tank(p0)
  if ring(x, y) and action == "building" then
    local o = string.format("(%d,%d)", x - PAD[1], y - PAD[2])
    A.walls[#A.walls + 1] = o
    if not A.first then A.first = { x - PAD[1], y - PAD[2] } end
    g.log(string.format("EX7_WALL t=%d ring wall at (%d,%d) offset %s tank=(%s,%s)", g.tick(), x, y, o,
      tostring(t and t.mx), tostring(t and t.my)))
  else
    g.log(string.format("EX7_BUILT t=%d %s (%d,%d)", g.tick(), action, x, y))
  end
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if p ~= p0 then return end
  A.lgm_dead = A.lgm_dead + 1
  g.log(string.format("EX7_LGM_DIED t=%d at (%d,%d)", g.tick(), mx, my))
end

function on_tank_killed(g, victim, killer, cause, scripted)
  if victim == p0 then
    A.tank_dead = A.tank_dead + 1
    g.log(string.format("EX7_TANK_DIED t=%d cause=%s", g.tick(), tostring(cause)))
  end
end

function on_tank_hit(victim, attacker, cause, amount, pill, scripted)
  if victim ~= p0 or pill == nil then return end
  A.hits = A.hits + 1
  local t = game.tank(p0)
  if t and t.mx == PAD[1] and t.my == PAD[2] then
    A.hits_pad = A.hits_pad + 1
    game.log(string.format("EX7_HIT_ON_PAD t=%d tank=(%.2f,%.2f) walls=%d", game.tick(),
      (t.wx or 0) / 256, (t.wy or 0) / 256, #A.walls))
  end
end

local function ring_wall_up(g)
  for dy = -1, 1 do
    for dx = -1, 1 do
      if dx ~= 0 or dy ~= 0 then
        local tt = g.map_tile(PAD[1] + dx, PAD[2] + dy)
        if tt == g.TERRAIN.building or tt == g.TERRAIN.half_building then return true end
      end
    end
  end
  return false
end

function on_tick(g, tick)
  local t = g.tank(p0)
  if not A.stocked and t and not t.dead then
    A.stocked = true
    g.set_stocks(p0, { armour = ARMOUR0, shells = SHELLS0, trees = TREES, mines = 0 })
    g.log(string.format("EX7 stocked t=%d armour=%d shells=%d trees=%d", tick, ARMOUR0, SHELLS0, TREES))
    return
  end
  if not A.filled and t and not t.boat and (t.mx ~= SPAWN[1] or t.my ~= SPAWN[2]) then
    A.filled = true
    g.set_tile(SPAWN[1], SPAWN[2], g.TERRAIN.grass)
  end
  if tick >= A.next_stock then
    A.next_stock = tick + 300
    A.flip = 1 - A.flip
    for i = 1, g.num_bases() do
      if g.base(i) then g.set_base_stock(i, 90, 90, 90 - A.flip) end
    end
  end
  if not (A.stocked and t) or t.dead then return end
  local on_pad = t.mx == PAD[1] and t.my == PAD[2]
  if on_pad and not A.arrive then
    A.arrive = tick
    g.log(string.format("EX7 on_pad t=%d arm=%d trees=%d", tick, t.armour, t.trees))
  end
  if on_pad and ring_wall_up(g) then
    A.parked = A.parked + 2
    -- the tank's spot on the pad (0..1 inside the square), logged when it moves
    local fx, fy = ((t.wx or 0) % 256) / 256, ((t.wy or 0) % 256) / 256
    local s = string.format("(%.2f,%.2f)", fx, fy)
    A.spot_n = A.spot_n + 1
    if s ~= A.last_spot and (A.spot_n % 25 == 0 or not A.last_spot) then
      A.last_spot = s
      g.log(string.format("EX7_SPOT t=%d tank on pad at %s of the square (0.5,0.5 = middle) arm=%d",
        tick, s, t.armour))
    end
  end
  if tick % 1000 == 0 then
    local b = g.builder(p0)
    g.log(string.format("EX7_STATE t=%d tank=(%d,%d) arm=%d sh=%d trees=%d lgm=%s walls=%s",
      tick, t.mx, t.my, t.armour, t.shells, t.trees, tostring(b and b.state), table.concat(A.walls, "+")))
  end
end

VERDICT_CHECK = function(g)
  local t = g.tank(p0)
  local s = string.format("first=%s walls=%s parked=%d spot=%s hits_on_pad=%d/%d arrive=%s arm=%s lgm_dead=%d tank_dead=%d",
    A.first and string.format("(%d,%d)", A.first[1], A.first[2]) or "none",
    #A.walls > 0 and table.concat(A.walls, "+") or "-", A.parked, tostring(A.last_spot),
    A.hits_pad, A.hits, tostring(A.arrive), tostring(t and t.armour), A.lgm_dead, A.tank_dead)
  g.log("EX7_RESULT " .. s)
  if not EXPECT then return true, s end
  if not A.first then return false, "no ring wall built; " .. s end
  if A.first[1] ~= EXPECT[1] or A.first[2] ~= EXPECT[2] then
    return false, string.format("first wall not at offset (%d,%d); ", EXPECT[1], EXPECT[2]) .. s
  end
  return true, s
end
