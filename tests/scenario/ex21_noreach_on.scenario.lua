-- GATE: ticks=20000 bots=0 ai=yesfull gametype=open
-- GATE: skip=video arena (knob on/off pair), not a gate test; run alone with --only ex21_noreach_on --run-skipped
--
-- ex21_noreach_on -- ex16_riverNW layout, but NW (101,130) stays grass between deep-sea W and N: the planner takes NW as the base shield wall (a grass square has no river reach check), the builder cannot walk to it, the wall job is held why=no_reach. HELM shipped: after 100 brain ticks (2 s) of that hold the tank leaves the base and the base is blocked 30 s (BSV2_NO_REACH_LIMIT).
-- Copy of ex16_riverNW_on (2026-12-11): test for BSV2_NO_REACH_LIMIT. Generator: D:/Development/gh_util_tests/work/ex21/gen.py.
-- Copy of ex17_seablock_on (not edited), 2026-12-11: test for
-- REFUEL_REJECT_UNSHIELDABLE / REFUEL_UNUSABLE_BLOCK_TICKS / BSV2_WATER_WALL.
-- Calm neutral pill (-5,-5) from our only base pad (102,131). Deep sea on the whole box between pill and pad and on the pill-side pad ring squares W NW N NE SW (every ring square a shell line crosses: W NW N; the walls base_shield_v2.plan / bsc_order_plan / the old side-square rule can take are ring squares only). E SE S stay grass (way in; a pill hit pushes the tank SE onto land, not sea).
-- 2026-12-11 video test (REFUEL_FIRE_PAD_TIE).
-- "Act normally": shipped HELM preset (ON: no cfg tokens at all; OFF: only
-- REFUEL_FIRE_PAD_TIE=false). No forced goals, moves or armour drains. Start
-- setup only: armour 25, shells 2, trees 4 (so the bot wants to refuel), base
-- stock 90/90/90 once, base_armour_give=1 (slow refuel so the pills get shots).
-- The spawn pond (112,134) is filled once the tank leaves it (as ex15).
-- Map: copy of ex15_nowall_on.map (bsv2_shield_a_corner.map: open grass, one base).

local TOKENS = ""
local LAYOUT = "grassNW"
local p0 = 0
local PAD = { 102, 131 }
local PILLS = { { 97, 126 } }
local FORESTS = { { 104, 133 }, { 105, 133 }, { 106, 133 }, { 104, 134 }, { 105, 134 }, { 106, 134 }, { 104, 135 }, { 105, 135 } }
local TREES = 4
local SPAWN = { 112, 134 }
local ARMOUR0, SHELLS0 = 25, 2

local A = { pills = {}, stocked = false, filled = false, on_pad = false, near = false,
            arrivals = 0, leaves = 0, hits = 0, hits_pad = 0, built = 0, walls = 0,
            tank_dead = 0, lgm_dead = 0, first_left_after_hit = nil, hit_since_arrive = 0,
            min_arm = nil, last_arm = nil, pill_dead = 0 }

local function sea_square(x, y)
  if LAYOUT ~= "seablock" and LAYOUT ~= "riverNW" and LAYOUT ~= "grassNW" and LAYOUT ~= "seablock7" and LAYOUT ~= "seablockE" then return false end
  local P = PILLS[1]
  if x == PAD[1] and y == PAD[2] then return false end
  if LAYOUT == "river" then return false end
  if LAYOUT == "riverNW" and x == PAD[1] - 1 and y == PAD[2] - 1 then return false end   -- NW stays for the river
  if LAYOUT == "grassNW" and x == PAD[1] - 1 and y == PAD[2] - 1 then return false end   -- NW stays grass (the wall square)
  if LAYOUT == "seablockN" then
    local ring = math.abs(x - PAD[1]) <= 1 and math.abs(y - PAD[2]) <= 1
    if x == PAD[1] and y < PAD[2] then return false end                          -- N square and a grass lane north
    if ring then return true end                                                  -- every other ring square
    if x >= P[1] and x <= PAD[1] and y >= P[2] and y <= PAD[2] then return true end
    return false
  end
  if x == P[1] and y == P[2] then return false end
  if x >= P[1] and x <= PAD[1] and y >= P[2] and y <= PAD[2] then return true end   -- pill..pad box
  local ring = math.abs(x - PAD[1]) <= 1 and math.abs(y - PAD[2]) <= 1
  if LAYOUT == "seablock7" then
    if ring and not (x == PAD[1] + 1 and y == PAD[2]) then return true end        -- 7 ring squares, east left open
    return false
  end
  if LAYOUT == "seablockE" then
    if ring and (x < PAD[1] or y < PAD[2] or (x == PAD[1] + 1 and y == PAD[2])) then return true end  -- + E (ex17d built a wall there)
    return false
  end
  if ring and (x < PAD[1] or y < PAD[2]) then return true end                     -- W NW N NE SW (pill side)
  return false
end

function on_setup(g)
  g.set_rule("base_armour_give", 1)
  for k, P in ipairs(PILLS) do
    local n, code = g.add_pill(P[1], P[2], game.NEUTRAL, 15)
    if not n then g.log("EX17_SETUP add_pill refused: " .. tostring(code)) end
    A.pills[k] = n
    g.log(string.format("EX17_SETUP pill#%s at (%d,%d) d=(%d,%d) straight=%.2f", tostring(n), P[1], P[2],
      P[1] - PAD[1], P[2] - PAD[2], math.sqrt((P[1] - PAD[1]) ^ 2 + (P[2] - PAD[2]) ^ 2)))
  end
  for _, f in ipairs(FORESTS) do g.set_tile(f[1], f[2], g.TERRAIN.forest) end
  local sea = {}
  for y = PAD[2] - 8, PAD[2] + 2 do
    for x = PAD[1] - 8, PAD[1] + 2 do
      if sea_square(x, y) then g.set_tile(x, y, g.TERRAIN.deep_sea); sea[#sea + 1] = string.format("(%d,%d)", x, y) end
    end
  end
  if LAYOUT == "riverNW" then
    g.set_tile(101, 130, g.TERRAIN.river)
    g.log("EX17_RIVER (101,130)")
  end
  if LAYOUT == "river" then
    for _, r in ipairs({ { 101, 131 }, { 101, 130 }, { 102, 130 }, { 103, 130 }, { 101, 132 } }) do
      g.set_tile(r[1], r[2], g.TERRAIN.river)
      g.log(string.format("EX17_RIVER (%d,%d)", r[1], r[2]))
    end
  end
  g.log(string.format("EX17_SETUP layout=%s sea=%d", LAYOUT, #sea))
  for i = 1, #sea, 8 do g.log("EX17_SEA " .. table.concat(sea, " ", i, math.min(i + 7, #sea))) end
  local nb = 0
  for i = 1, g.num_bases() do
    local b = g.base(i)
    if b then
      nb = nb + 1
      g.set_base_owner(i, p0)
      g.set_base_stock(i, 90, 90, 90)
      g.log(string.format("EX17_SETUP base %d at (%s,%s)", i, tostring(b.x or b.mx), tostring(b.y or b.my)))
    end
  end
  g.log(string.format("EX17_SETUP bases=%d num_bases=%d", nb, g.num_bases()))
  local t = { slot = p0, name = "HELM", team = 0 }
  if TOKENS ~= "" then t.init = g.init_tokens(TOKENS) end
  g.spawn_bot(t)
  g.log(string.format("EX17_SETUP %s tokens='%s' pad=(%d,%d)", GATE_NAME or "?", TOKENS, PAD[1], PAD[2]))
end

function on_built(g, p, action, x, y, scripted)
  if p ~= p0 or scripted then return end
  local t = g.tank(p0)
  if action ~= "trees" then
    A.built = A.built + 1
    if action == "building" then A.walls = A.walls + 1 end
  end
  g.log(string.format("EX17_BUILT t=%d %s (%d,%d) tank=(%s,%s) arm=%s trees=%s",
    g.tick(), action, x, y, tostring(t and t.mx), tostring(t and t.my), tostring(t and t.armour), tostring(t and t.trees)))
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if p ~= p0 then return end
  A.lgm_dead = A.lgm_dead + 1
  g.log(string.format("EX17_LGM died t=%d at (%d,%d)", g.tick(), mx, my))
end

function on_tank_killed(g, victim, killer, cause, scripted)
  if victim ~= p0 then return end
  A.tank_dead = A.tank_dead + 1
  local t = g.tank(p0)
  g.log(string.format("EX17_TANK died t=%d cause=%s on_pad=%s near_pad=%s", g.tick(), tostring(cause),
    tostring(A.on_pad), tostring(A.near)))
  A.on_pad, A.near = false, false
end

function on_tank_hit(victim, attacker, cause, amount, pill, scripted)
  if victim ~= p0 or pill == nil then return end
  A.hits = A.hits + 1
  local t = game.tank(p0)
  if not t then return end
  local where = (t.mx == PAD[1] and t.my == PAD[2]) and "pad"
    or ((math.abs(t.mx - PAD[1]) <= 1 and math.abs(t.my - PAD[2]) <= 1) and "ring" or "away")
  if where == "pad" then A.hits_pad = A.hits_pad + 1; A.hit_since_arrive = A.hit_since_arrive + 1 end
  game.log(string.format("EX17_HIT t=%d pill=%s %s tank=(%d,%d) arm=%d", game.tick(), tostring(pill), where, t.mx, t.my, t.armour))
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
  if not (A.stocked and t) or t.dead then return end
  if A.min_arm == nil or t.armour < A.min_arm then A.min_arm = t.armour end
  A.last_arm = t.armour
  local on_pad = t.mx == PAD[1] and t.my == PAD[2]
  if on_pad and not A.on_pad then
    A.arrivals = A.arrivals + 1
    A.hit_since_arrive = 0
    A.arrive_tick = tick
    g.log(string.format("EX17_ARRIVE n=%d t=%d arm=%d shells=%d trees=%d", A.arrivals, tick, t.armour, t.shells, t.trees))
  elseif A.on_pad and not on_pad then
    A.leaves = A.leaves + 1
    if A.hit_since_arrive > 0 and not A.first_left_after_hit then A.first_left_after_hit = tick end
    g.log(string.format("EX17_LEAVE n=%d t=%d arm=%d stay=%d pad_hits=%d to=(%d,%d)", A.leaves, tick, t.armour,
      tick - (A.arrive_tick or tick), A.hit_since_arrive, t.mx, t.my))
  end
  A.on_pad = on_pad
  A.near = math.abs(t.mx - PAD[1]) <= 1 and math.abs(t.my - PAD[2]) <= 1
  -- ex21: a far leave = more than 2 squares off the base after a base hit,
  -- before any tank death (a pill hit only shoves the tank one square).
  if A.hits_pad > 0 and A.tank_dead == 0 and not A.far_left
     and math.max(math.abs(t.mx - PAD[1]), math.abs(t.my - PAD[2])) > 2 then
    A.far_left = tick
    g.log(string.format("EX21_FAR_LEAVE t=%d arm=%d pad_hits=%d tank=(%d,%d)", tick, t.armour, A.hits_pad, t.mx, t.my))
  end
  if tick % 1000 == 0 then
    local b = g.builder(p0)
    g.log(string.format("EX17_STATE t=%d tank=(%d,%d) arm=%d shells=%d trees=%d lgm=%s", tick, t.mx, t.my,
      t.armour, t.shells, t.trees, tostring(b and b.state)))
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("EX17_RESULT %s arrivals=%d leaves=%d hits=%d pad_hits=%d walls=%d other_built=%d tank_dead=%d lgm_dead=%d min_arm=%s end_arm=%s left_after_hit=%s",
    GATE_NAME or "?", A.arrivals, A.leaves, A.hits, A.hits_pad, A.walls, A.built - A.walls, A.tank_dead, A.lgm_dead,
    tostring(A.min_arm), tostring(A.last_arm), tostring(A.first_left_after_hit)) .. " far_left=" .. tostring(A.far_left)
  g.log(s)
  if A.arrivals == 0 then return false, "never reached the pad; " .. s end
  return true, s
end

-- == Gate verdict (2026-12-11) ==
-- knob on (HELM as shipped): PASS = the fix shows: the tank leaves the base
-- (more than 2 squares off) after a pill hit there (the no_reach limit),
-- before any tank death. (One base on the map: after the 30 s block the
-- refuel comes back to it, so a later death does not count.)
-- The arena's own check above still runs and logs its RESULT lines; only
-- its pass/fail is replaced here.
local result_lines = VERDICT_CHECK
VERDICT_CHECK = function(g, tick)
  local ok, s = result_lines(g, tick)
  if not ok then s = (string.gsub(s, "^[^;]*; ", "", 1)) end
  if A.hits_pad >= 1 and A.far_left then return true, s end
  return false, "fix did not show: no leave after a base hit before a tank death; " .. s
end
