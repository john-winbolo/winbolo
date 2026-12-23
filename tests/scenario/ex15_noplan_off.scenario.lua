-- GATE: ticks=9000 bots=0 ai=yesfull gametype=open
-- GATE: skip=video arena (knob on/off pair), not a gate test; run alone with --only ex15_noplan_off --run-skipped
--
-- ex15_noplan_off -- as ex15_noplan_on with REFUEL_FIRE_PAD_TIE=false (old rule): the tank waits on the pad under fire. PASS = that old bug shows.
-- 2026-12-11 video test for REFUEL_FIRE_PAD_TIE (bug C). Copied from ex13.
--
-- The g08 case: the tank refuels at its base; a firing pill sits at (-5,-5)
-- from the pad (straight line 7.07, inside the pill's range 8; Manhattan 10,
-- outside). ON: the pill is in pill_threats, the base shield plans a wall
-- and the builder puts it up. OFF (cfg PILL_THREATS_EUCLID=false and
-- RANGE_EUCLID=false): the pill is not a threat to the pad, no wall, the
-- tank sits on the pad under fire.
-- Map: copy of bsv2_shield_a_corner.map (open grass, our base (102,131),
-- spawn pond (112,134) filled once the tank leaves it).
-- The pill fires at its own (calm) interval; ANGRY forces fast fire when the tank is within 2 squares of
-- the pad, so the tank still drives in.

local TOKENS = "cfg=PILL_THREATS_EUCLID=false;cfg=RANGE_EUCLID=false;cfg=REFUEL_FIRE_PAD_TIE=false"
local WANT   = "none"          -- "wall" (ON) or "none" (OFF)
local p0 = 0
local PAD = { 102, 131 }
local PILL = { 97, 126 }       -- (-5,-5) from the pad
local FORESTS = { { 104, 133 }, { 105, 133 }, { 106, 133 }, { 104, 134 }, { 105, 134 }, { 106, 134 }, { 104, 135 }, { 105, 135 } }
local TREES = 4
local SPAWN = { 112, 134 }
local ARMOUR0, SHELLS0 = 25, 2
local FULL = 40
local ANGRY_NEAR = 2
local ANGRY = false           -- true: force fast fire (too fast: the tank dies before any wall)

local A = { pill_n = nil, stocked = false, filled = false, next_stock = 300,
            next_angry = 0, angry_low = false, angry_on = false,
            builds = 0, repairs = 0, lgm_dead = 0, other_built = 0,
            parked = 0, on_tank = 0, on_tank_pad = 0, min_arm = nil, max_arm = 0,
            arrive = nil, full_at = nil, first_wall = nil, tank_dead = 0 }

local function ring_key(x, y)
  if x == PAD[1] and y == PAD[2] then return nil end
  if math.abs(x - PAD[1]) <= 1 and math.abs(y - PAD[2]) <= 1 then return y * 256 + x end
  return nil
end

function on_setup(g)
  g.set_rule("base_armour_give", 1)
  local n, code = g.add_pill(PILL[1], PILL[2], game.NEUTRAL, 15)
  if not n then g.log("EX6_ARENA add_pill refused: " .. tostring(code)) end
  A.pill_n = n
  for _, f in ipairs(FORESTS) do g.set_tile(f[1], f[2], g.TERRAIN.forest) end
  for i = 1, g.num_bases() do
    if g.base(i) then
      g.set_base_owner(i, p0)
      g.set_base_stock(i, 90, 90, 90)
    end
  end
  local t = { slot = p0, name = "HELM", team = 0 }
  if TOKENS ~= "" then t.init = g.init_tokens(TOKENS) end
  g.spawn_bot(t)
  g.log(string.format("EX6_ARENA %s pad=(%d,%d) pill#%s=(%d,%d) d=(%d,%d) straight=%.2f manhattan=%d want=%s",
    GATE_NAME or "?", PAD[1], PAD[2], tostring(n), PILL[1], PILL[2], PILL[1] - PAD[1], PILL[2] - PAD[2],
    math.sqrt((PILL[1] - PAD[1]) ^ 2 + (PILL[2] - PAD[2]) ^ 2),
    math.abs(PILL[1] - PAD[1]) + math.abs(PILL[2] - PAD[2]), WANT))
end

function on_built(g, p, action, x, y, scripted)
  if p ~= p0 or scripted then return end
  local t = g.tank(p0)
  local near = t and math.abs(t.mx - PAD[1]) <= 1 and math.abs(t.my - PAD[2]) <= 1
  local k = near and ring_key(x, y)
  if k and action == "building" then
    A.builds = A.builds + 1
    if not A.first_wall then A.first_wall = { x, y } end
    g.log(string.format("EX6_WALL up t=%d (%d,%d) ring tank=(%d,%d) arm=%d", g.tick(), x, y, t.mx, t.my, t.armour))
  elseif k and action == "repair" then
    A.repairs = A.repairs + 1
  else
    A.other_built = A.other_built + 1
  end
  g.log(string.format("EX6_BUILT t=%d %s (%d,%d)%s tank=(%s,%s) arm=%s trees=%s",
    g.tick(), action, x, y, k and " ring" or "", tostring(t and t.mx), tostring(t and t.my),
    tostring(t and t.armour), tostring(t and t.trees)))
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if p ~= p0 then return end
  A.lgm_dead = A.lgm_dead + 1
  g.log(string.format("EX6_LGM died t=%d at (%d,%d)", g.tick(), mx, my))
end

function on_tank_killed(g, victim, killer, cause, scripted)
  if victim == p0 then
    A.tank_dead = A.tank_dead + 1
    g.log(string.format("EX6_TANK died t=%d cause=%s", g.tick(), tostring(cause)))
    if A.tank_dead == 1 and A.ex13_near then A.ex13_dead_pad = true end
  end
end

function on_tank_hit(victim, attacker, cause, amount, pill, scripted)
  if victim ~= p0 or pill == nil then return end
  A.on_tank = A.on_tank + 1
  local t = game.tank(p0)
  if t and math.abs(t.mx - PAD[1]) <= 1 and math.abs(t.my - PAD[2]) <= 1 then
    A.on_tank_pad = A.on_tank_pad + 1
    game.log(string.format("EX6_HIT on pad t=%d arm=%d (hit %d)", game.tick(), t.armour, A.on_tank_pad))
    if A.tank_dead == 0 then A.ex13_hits_life1 = (A.ex13_hits_life1 or 0) + 1 end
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
    return
  end
  if not A.filled and t and not t.boat and (t.mx ~= SPAWN[1] or t.my ~= SPAWN[2]) then
    A.filled = true
    g.set_tile(SPAWN[1], SPAWN[2], g.TERRAIN.grass)
  end
  if tick >= A.next_stock then
    A.next_stock = tick + 300
    A.flip = 1 - (A.flip or 0)
    for i = 1, g.num_bases() do
      if g.base(i) then g.set_base_stock(i, 90, 90, 90 - A.flip) end
    end
  end
  if A.pill_n and not A.angry_on and t and not t.dead
     and math.abs(t.mx - PAD[1]) <= ANGRY_NEAR and math.abs(t.my - PAD[2]) <= ANGRY_NEAR then
    A.angry_on = true
    g.log(string.format("EX6_ARENA tank near pad t=%d tank=(%d,%d)", tick, t.mx, t.my))
  end
  if ANGRY and A.angry_on and A.pill_n and tick >= A.next_angry then
    A.next_angry = tick + 50
    A.angry_low = not A.angry_low
    g.set_pill_armour(A.pill_n, A.angry_low and 14 or 15)
    g.set_pill_speed(A.pill_n, 6)
  end
  if not (A.stocked and t) or t.dead then return end
  A.ex13_near = math.abs(t.mx - PAD[1]) <= 1 and math.abs(t.my - PAD[2]) <= 1
  if A.tank_dead == 0 and (A.ex13_hits_life1 or 0) > 0 and not A.ex13_near and not A.ex13_left then
    A.ex13_left = tick
    g.log(string.format("EX13_LEFT_PAD t=%d after %d pad hits tank=(%d,%d) arm=%d", tick, A.ex13_hits_life1, t.mx, t.my, t.armour))
  end
  if A.tank_dead == 0 and A.ex13_near and A.arrive then
    A.ex13_low = math.min(A.ex13_low or 99, t.armour)
  end
  if A.min_arm == nil or t.armour < A.min_arm then A.min_arm = t.armour end
  if t.armour > A.max_arm then A.max_arm = t.armour end
  local on_pad = t.mx == PAD[1] and t.my == PAD[2]
  if on_pad and not A.arrive then
    A.arrive = tick
    g.log(string.format("EX6_ARENA on_pad t=%d arm=%d trees=%d", tick, t.armour, t.trees))
  end
  if t.armour >= FULL and not A.full_at and A.arrive then
    A.full_at = tick
    g.log(string.format("EX6_ARENA armour_full t=%d", tick))
  end
  if on_pad and ring_wall_up(g) then A.parked = A.parked + 2 end
  if tick % 500 == 0 then
    local b = g.builder(p0)
    g.log(string.format("EX6_STATE t=%d tank=(%d,%d) arm=%d trees=%d lgm=%s hits_on_pad=%d",
      tick, t.mx, t.my, t.armour, t.trees, tostring(b and b.state), A.on_tank_pad))
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("walls%d repairs%d lgm_dead%d parked%d hit_pad%d/%d arm%s>%d arrive=%s full=%s first_wall=%s tank_dead=%d",
    A.builds, A.repairs, A.lgm_dead, A.parked, A.on_tank_pad, A.on_tank, tostring(A.min_arm), A.max_arm,
    tostring(A.arrive), tostring(A.full_at),
    A.first_wall and string.format("(%d,%d)", A.first_wall[1], A.first_wall[2]) or "none", A.tank_dead)
  g.log("EX6_RESULT " .. s)
  local e13 = string.format("EX13_NOPLAN %s hits_on_pad_life1=%d arm_low_on_pad=%s left_pad_after_hit=%s died_on_pad=%s walls=%d",
    GATE_NAME or "?", A.ex13_hits_life1 or 0, tostring(A.ex13_low), tostring(A.ex13_left), tostring(A.ex13_dead_pad or false), A.builds)
  g.log(e13)
  if A.arrive and (A.ex13_hits_life1 or 0) >= 3 and not A.ex13_left then
    return false, "waited on the pad under pill fire, never aborted; " .. e13
  end
  if A.arrive then return true, e13 end
  if not A.arrive then return false, "never reached the pad; " .. s end
  if WANT == "wall" then
    if A.builds < 1 then return false, "no ring wall built; " .. s end
    return true, s
  else
    if A.builds > 0 then return false, "a ring wall went up; " .. s end
    if A.on_tank_pad < 1 then return false, "no pill hits on the pad; " .. s end
    return true, s
  end
end

-- == Gate verdict (2026-12-11) ==
-- knob off (old rule): PASS = the old bug shows:
-- no shield plan: the tank waits on the pad under fire (3+ hits) and never aborts.
-- The arena's own check above still runs and logs its RESULT lines; only
-- its pass/fail is replaced here.
local result_lines = VERDICT_CHECK
VERDICT_CHECK = function(g, tick)
  local ok, s = result_lines(g, tick)
  if not ok then s = (string.gsub(s, "^[^;]*; ", "", 1)) end
  if A.arrive ~= nil and (A.ex13_hits_life1 or 0) >= 3 and A.ex13_left == nil then return true, s end
  return false, "bug did not show: want 3+ pad hits in the first life and no abort; " .. s
end
