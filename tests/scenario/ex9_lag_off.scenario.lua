-- GATE: ticks=18000 bots=0 ai=yesfull gametype=open
-- GATE: skip=video arena (knob on/off pair), not a gate test; run alone with --only ex9_lag_off --run-skipped --ds-args "-brain-lag-ms 100"
--
-- ex9_lag_off -- pill interval 47 with -brain-lag-ms (DSX), knob off: old gate 45, lag ignored.
-- 2026-12-11 video test for C.BSV2_REPAIR_ONE_LEFT. Copy of ex2_bss_on with the
-- pill held at speed 47 (g.set_pill_speed every tick) once the first ring wall
-- stands, and its own verdict.
--
-- Layout from the brain's unit tests (brains/GoalHunter):
--   test_base_shield_v2.lua 3 / test_base_shield_sustain.lua 4 / test_base_shield_close_pill.lua 12: pad (102,131), pill (101,132) on the pad corner, forest (105,131), 0 trees; the plan's wall is the corner square (102,132), park grid (3,3)
--   Arena change: a forest patch of 8 squares 2-4 squares from the pad, off the pill's shell
--   lines and in the clip view, so the harvest trips in the repair gaps show;
--   the tank starts with 2 trees (one build), so it must harvest more than once
-- Map: tests/scenario/maps/bsv2_shield_a_corner.map, open grass 92..160 (its middle is
-- (126,126), so the loader does not move it), our base at (102,131), and a
-- one-square spawn pond at (112,134), filled with grass once the tank has
-- driven off. The script puts down the pill (neutral, 15 armour, calm), the
-- forest, and the tank's stocks: 15 armour, 2 shells, 2 trees, 0 mines.
-- The base is kept full (re-asserted every 3 s) and gives 1 armour a give
-- (base_armour_give 1, classic 5), so the refuel runs about 35 s and the
-- loop has time to go round. The brain still models the classic give.
-- The pill stays calm (classic interval).
--
-- What is counted (the scenario API, on_built / on_lgm_died / on_tank_hit
-- and the tiles of the 8 pad ring squares):
--   builds   on_built "building" on a pad ring square, the tank on the pad
--            area (within 1 square of the pad: a shell hit shoves it)
--   repairs  a ring square that was a half wall made whole (the engine
--            says "building"; watch_ring's tile before tells), pad area
--   harvests on_built "trees" with the tank on the pad area (a sustain
--            harvest trip; trees cut on the drive in do not count)
--   (walls the tank builds elsewhere, e.g. wall_shield after a respawn, are
--   "other" and do not count)
--   lgm_dead on_lgm_died for our builder
--   parked   game ticks the tank sat on the pad with a ring wall standing
--   on_tank  pill shells that hit the tank while it was on the pad
--   armour   the tank's armour, lowest after the stock and at the end
--
-- PASS: a ring wall built (on (101,131)), the tank parked on the pad with a
-- wall up for 10 s or more, 3 or more repairs, every repair made with 1 hit left on the wall (C.BSV2_REPAIR_AT_HITS 4),
-- one job per builder trip (no road on a ring square, no trip with two
-- jobs, at most 1 trip with no job), 2 or more harvest trips with the wall up (in the repair gaps),
-- no wall lost to rubble while the tank had trees, the builder never died, the tank
-- never died before its armour was full, and the armour reached full (40).
--
-- Clock: game.tick() counts 100 a second and goes up by 2 a frame (README,
-- "The clock doubled"). Durations below are in that unit.

local TOKENS = "cfg=BSV2_REPAIR_ONE_LEFT=false"
local WANT   = "loop"          -- "loop", "old" or "skip"
local ANGRY  = false
local p0 = 0
local PAD = { 102, 131 }
local PILL = { 101, 132 }
local FORESTS = { { 104, 133 }, { 105, 133 }, { 106, 133 }, { 104, 134 }, { 105, 134 }, { 106, 134 }, { 104, 135 }, { 105, 135 } }
local WALL = { 101, 131 }          -- the plan's wall square from the unit test, or nil
local TREES = 2
local SPAWN = { 112, 134 }
local ARMOUR0, SHELLS0 = 15, 2
local FULL = 40
local GAP_HARVESTS = 2           -- harvest trips with a ring wall up (in the repair gaps)
local MIN_REPAIRS = 3            -- repair cycles in the refuel
local ANGRY_NEAR = 99            -- the pill is angry from the start (squares from the pad)
local PILL_SPEED = 47             -- engine gt between the pill's shots
local EXPECT = "any"

local A = { pill_n = nil, stocked = false, filled = false, next_stock = 300,
            flip = 0, next_angry = 0, angry_low = false,
            builds = 0, repairs = 0, harvests = 0, lgm_dead = 0, other_built = 0,
            parked = 0, on_tank = 0, on_tank_pad = 0, min_arm = nil, max_arm = 0,
            arrive = nil, full_at = nil, ring = {}, wall_sq = {}, out_ticks = 0,
            out_near = 0, tank_dead = 0, first_wall = nil,
            rep_late = 0, rep_early = 0, ring_roads = 0,
            trip = nil, trips = 0, trips_empty = 0, trips_multi = 0, trips_work = 0,
            gap_harvests = 0, rubble_trees = 0 }
local REPAIR_LEFT = 1            -- C.BSV2_REPAIR_AT_HITS 4: repair a half wall with 1 hit left
                                 -- (pill interval 100 gt >= BSV2_REPAIR_LATE_MIN_IV 50)

local function ring_key(x, y)
  if x == PAD[1] and y == PAD[2] then return nil end
  if math.abs(x - PAD[1]) <= 1 and math.abs(y - PAD[2]) <= 1 then return y * 256 + x end
  return nil
end

function on_setup(g)
  g.set_rule("base_armour_give", 1)
  local n, code = g.add_pill(PILL[1], PILL[2], game.NEUTRAL, 15)
  if not n then g.log("BSV2_ARENA add_pill refused: " .. tostring(code)) end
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
  g.log(string.format("BSV2_ARENA %s pad=(%d,%d) pill#%s=(%d,%d) trees=%d want=%s",
    GATE_NAME or "?", PAD[1], PAD[2], tostring(n), PILL[1], PILL[2], TREES, WANT))
end

function on_built(g, p, action, x, y, scripted)
  if p ~= p0 or scripted then return end
  local t = g.tank(p0)
  local near = t and math.abs(t.mx - PAD[1]) <= 1 and math.abs(t.my - PAD[2]) <= 1
  local k = near and ring_key(x, y)
  if A.trip then A.trip.acts = A.trip.acts + 1; A.trip.what = (A.trip.what or "") .. action .. " " end
  if k and action == "road" then A.ring_roads = A.ring_roads + 1 end
  if action == "trees" and near then
    A.harvests = A.harvests + 1
  elseif k and WANT == "skip" and A.tank_dead > 0 then
    A.other_built = A.other_built + 1   -- skip: only the life that met the angry pill
  elseif k and (action == "repair" or (action == "building" and A.ring[k]
                 and A.ring[k]:sub(1, #tostring(g.TERRAIN.half_building) + 1)
                     == tostring(g.TERRAIN.half_building) .. "/")) then
    -- the engine reports a half wall made whole as "building": the tile
    -- before (watch_ring) tells a repair from a build
    A.repairs = A.repairs + 1
    local left = tonumber(A.ring[k]:match("/(%d+)$"))
    if left == REPAIR_LEFT then A.rep_late = A.rep_late + 1 else A.rep_early = A.rep_early + 1 end
    g.log(string.format("BSV2_REPAIR t=%d (%d,%d) hits_left_before=%s", g.tick(), x, y, tostring(left)))
  elseif k and action == "building" then
    A.builds = A.builds + 1
    A.wall_sq[k] = (A.wall_sq[k] or 0) + 1
    if not A.first_wall then A.first_wall = { x, y } end
  else
    A.other_built = A.other_built + 1
  end
  g.log(string.format("BSV2_BUILT t=%d %s (%d,%d)%s tank=(%s,%s) arm=%s trees=%s",
    g.tick(), action, x, y, k and " ring" or "", tostring(t and t.mx), tostring(t and t.my),
    tostring(t and t.armour), tostring(t and t.trees)))
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if p ~= p0 then return end
  -- only a builder lost while the tank is on the pad area (the loop's
  -- builder); a death on some later job is logged, not counted
  local t = g.tank(p0)
  if t and math.abs(t.mx - PAD[1]) <= 1 and math.abs(t.my - PAD[2]) <= 1 then A.lgm_dead = A.lgm_dead + 1 end
  g.log(string.format("BSV2_LGM_DIED t=%d at (%d,%d) killer=%s", g.tick(), mx, my, tostring(killer)))
end

function on_tank_killed(g, victim, killer, cause, scripted)
  if victim == p0 then
    A.tank_dead = A.tank_dead + 1
    if not A.full_at then A.tank_dead_pre = (A.tank_dead_pre or 0) + 1 end
    g.log(string.format("BSV2_TANK_DIED t=%d cause=%s", g.tick(), tostring(cause)))
  end
end

function on_tank_hit(victim, attacker, cause, amount, pill, scripted)
  if victim ~= p0 or pill == nil then return end
  A.on_tank = A.on_tank + 1
  local t = game.tank(p0)
  if t and t.mx == PAD[1] and t.my == PAD[2] then A.on_tank_pad = A.on_tank_pad + 1 end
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

local function watch_ring(g, tick, t)
  for dy = -1, 1 do
    for dx = -1, 1 do
      if dx ~= 0 or dy ~= 0 then
        local x, y = PAD[1] + dx, PAD[2] + dy
        local k = y * 256 + x
        local s = string.format("%d/%d", g.map_tile(x, y) or -1, g.wall_shots(x, y) or 0)
        if A.ring[k] ~= nil and A.ring[k] ~= s then
          g.log(string.format("BSV2_RING t=%d (%d,%d) %s -> %s trees=%s", tick, x, y, A.ring[k], s,
            tostring(t and t.trees)))
          -- a wall lost to rubble while the tank had trees: a missed repair
          if s:match("^" .. g.TERRAIN.rubble .. "/") and A.ring[k]:match("^" .. g.TERRAIN.half_building .. "/")
             and t and not t.dead and (t.trees or 0) > 0 and not A.full_at then
            A.rubble_trees = A.rubble_trees + 1
          end
        end
        A.ring[k] = s
      end
    end
  end
end

function on_tick(g, tick)
  local t = g.tank(p0)
  if not A.stocked and t and not t.dead then
    A.stocked = true
    g.set_stocks(p0, { armour = ARMOUR0, shells = SHELLS0, trees = TREES, mines = 0 })
    g.log(string.format("BSV2_ARENA stocked t=%d armour=%d shells=%d trees=%d", tick, ARMOUR0, SHELLS0, TREES))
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
  -- The angry pill: real engine anger (shortest interval) and a hit the
  -- bot sees (armour 15 -> 14) every half second, put back in between.
  -- It turns angry as the tank comes near the pad, so the tank still
  -- drives in (an angry pill from the start sends it to take_cover).
  if ANGRY and A.pill_n and not A.angry_on and t and not t.dead
     and math.abs(t.mx - PAD[1]) <= ANGRY_NEAR and math.abs(t.my - PAD[2]) <= ANGRY_NEAR then
    A.angry_on = true
    g.log(string.format("BSV2_ARENA angry_on t=%d tank=(%d,%d)", tick, t.mx, t.my))
  end
  if ANGRY and A.angry_on and A.pill_n and tick >= A.next_angry then
    A.next_angry = tick + 50
    A.angry_low = not A.angry_low
    g.set_pill_armour(A.pill_n, A.angry_low and 14 or 15)
    g.set_pill_speed(A.pill_n, 6)
  end
  -- classic speed (100) for the drive in; the test speed once the first
  -- ring wall stands and the builder is back in the tank (a pill this fast
  -- kills the tank on the way in)
  local bb = g.builder(p0)
  if A.pill_n and A.first_wall and (A.fast_at or (bb and bb.state == "in_tank")) then
    if not A.fast_at then
      A.fast_at = tick
      g.log(string.format("EX9_FAST t=%d pill speed %d", tick, PILL_SPEED))
    end
    g.set_pill_speed(A.pill_n, PILL_SPEED)
  end
  watch_ring(g, tick, t)
  if not (A.stocked and t) or t.dead then return end
  if A.min_arm == nil or t.armour < A.min_arm then A.min_arm = t.armour end
  if t.armour > A.max_arm then A.max_arm = t.armour end
  local on_pad = t.mx == PAD[1] and t.my == PAD[2]
  if A.tank_dead == 0 and math.abs(t.mx - PAD[1]) <= 4 and math.abs(t.my - PAD[2]) <= 4 then A.came_near = true end
  if on_pad and not A.arrive then
    A.arrive = tick
    g.log(string.format("BSV2_ARENA on_pad t=%d (%.1f s) arm=%d trees=%d", tick, tick / 100, t.armour, t.trees))
  end
  if t.armour >= FULL and not A.full_at and A.arrive then
    A.full_at = tick
    g.log(string.format("BSV2_ARENA armour_full t=%d (%.1f s)", tick, tick / 100))
  end
  if on_pad and ring_wall_up(g) then A.parked = A.parked + 2 end
  local b = g.builder(p0)
  -- builder trips from the pad area during the refuel (until the armour
  -- is full; later trips are other jobs): one trip, one job (a build, a
  -- repair, or one harvest); a trip that does nothing, or a second
  -- order on the same trip (road then wall), is counted
  local near_pad = math.abs(t.mx - PAD[1]) <= 1 and math.abs(t.my - PAD[2]) <= 1
  if b and b.state ~= "in_tank" and b.state ~= "parachuting" and not A.trip and near_pad and not A.full_at
     and not (WANT == "skip" and A.tank_dead > 0) then
    A.trip = { start = tick, acts = 0, wall_up = A.first_wall ~= nil and ring_wall_up(g), trees0 = t.trees }
  elseif A.trip and (not b or b.state == "in_tank" or b.state == "parachuting") then
    A.trips = A.trips + 1
    if A.trip.acts == 0 then A.trips_empty = A.trips_empty + 1
    elseif A.trip.acts > 1 and not (A.trip.what or ""):match("^trees trees") then
      A.trips_multi = A.trips_multi + 1
    end
    if A.trip.wall_up and (A.trip.what or ""):match("^trees") then A.gap_harvests = A.gap_harvests + 1 end
    g.log(string.format("BSV2_TRIP t=%d..%d acts=%d %s%s trees=%s->%s", A.trip.start, tick, A.trip.acts,
      A.trip.what or "- ", A.trip.wall_up and "(gap)" or "", tostring(A.trip.trees0), tostring(t.trees)))
    A.trip = nil
  end
  if b and b.state ~= "in_tank" then
    A.out_ticks = A.out_ticks + 2
    if math.abs(b.mx - PAD[1]) <= 1 and math.abs(b.my - PAD[2]) <= 1
       and not (WANT == "skip" and A.tank_dead > 0) then A.out_near = A.out_near + 2 end
  end
  if tick % 500 == 0 then
    g.log(string.format("BSV2_STATE t=%d tank=(%d,%d) arm=%d sh=%d trees=%d lgm=%s",
      tick, t.mx, t.my, t.armour, t.shells, t.trees, tostring(b and b.state)))
  end
end

VERDICT_CHECK = function(g)
  local t = g.tank(p0)
  local arm = t and t.armour or -1
  local s = string.format("b%d r%d(late%d early%d) h%d dead%d park%d hit%d/%d arm%s>%d trips%d empty%d multi%d road%d gaph%d rubble%d",
    A.builds, A.repairs, A.rep_late, A.rep_early, A.harvests, A.lgm_dead, A.parked, A.on_tank_pad, A.on_tank,
    tostring(A.min_arm), A.max_arm, A.trips, A.trips_empty, A.trips_multi, A.ring_roads, A.gap_harvests, A.rubble_trees)
  g.log("BSV2_RESULT " .. s .. string.format(" arrive=%s full=%s out=%d near=%d first_wall=%s tank_dead=%d",
    tostring(A.arrive), tostring(A.full_at), A.out_ticks, A.out_near,
    A.first_wall and string.format("(%d,%d)", A.first_wall[1], A.first_wall[2]) or "none", A.tank_dead))
  g.log(string.format("EX9_RESULT %s speed=%d repairs=%d hit4=%d hit3=%d lgm_dead=%d rubble=%d tank_dead=%d arm_max=%d",
    GATE_NAME or "?", PILL_SPEED, A.repairs, A.rep_late, A.rep_early, A.lgm_dead, A.rubble_trees, A.tank_dead, A.max_arm))
  if A.builds < 1 then return false, "no ring wall built; " .. s end
  if A.lgm_dead > 0 then return false, "builder died; " .. s end
  -- the header's "the tank never died before its armour was full"
  if (A.tank_dead_pre or 0) > 0 then return false, "tank died before full armour; " .. s end
  if EXPECT == "late" then
    if A.rep_late < 2 or A.rep_early > 0 then return false, "want 2+ repairs, all at 1 hit left; " .. s end
  elseif EXPECT == "early" then
    -- the first repair may still come at 1 hit left: the bot measures the new
    -- interval from the fires after the switch
    if A.rep_early < 2 or A.rep_late > 1 then return false, "want 2+ repairs at 2 hits left; " .. s end
  elseif EXPECT == "none" then
    if A.repairs > 0 then return false, "want no repair; " .. s end
  end
  return true, s
end

-- == Gate verdict (2026-12-11) ==
-- knob off (old rule): PASS = the old bug shows:
-- with -brain-lag-ms 100 the old rule still repairs at 2 hits left: 2+ early repairs.
-- A tank death before full armour is a FAIL here too (2026-12-12): it is not
-- the bug this pair shows (the repair timing), and the HELM knobs that keep
-- the tank alive (LGM_DISPATCH_KEEP_SEEN and the rest) are on in both arenas.
-- The arena's own check above still runs and logs its RESULT lines; only
-- its pass/fail is replaced here.
local result_lines = VERDICT_CHECK
VERDICT_CHECK = function(g, tick)
  local ok, s = result_lines(g, tick)
  if not ok then s = (string.gsub(s, "^[^;]*; ", "", 1)) end
  if A.builds >= 1 and A.rep_early >= 2 and (A.tank_dead_pre or 0) == 0 then return true, s end
  return false, "bug did not show: want 2+ repairs at 2 hits left, tank alive to full armour; " .. s
end
