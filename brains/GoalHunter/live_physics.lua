-- =========================================================================
-- GoalHunter/live_physics.lua -- read the live game rules instead of the
-- classic numbers the constants were tuned on.
-- =========================================================================
--
-- Many constants in constants.lua encode a classic physics number: full
-- armour 40, 5 armour per shell hit, reload 13 ticks, pill armour 15, road
-- speed 16, and so on. A scenario can change any of these (rules) and a
-- tank's own modifiers (speed/accel/turn/reload/dealt/taken percent). The
-- engine now pushes both into info.rules and info.mods.
--
-- apply(info) runs once per think, before anything else reads C. For every
-- entry in ENTRIES it rewrites C[KEY] from the value the constant had before
-- this module touched it (its "base"), scaled by the live rule. Every scale
-- function returns the base value itself when the rules it reads are
-- classic, so under classic rules no constant changes and nothing is pushed
-- to C: behaviour is bit-for-bit the old brain.
--
-- A value someone else writes into C (a cfg= token, a difficulty bundle, a
-- test) becomes the new base the next time apply runs.
--
-- Knobs (constants.lua): LIVE_PHYSICS is the master switch (PRESETS.keel =
-- false). Each group below has its own LIVE_PHYSICS_<GROUP> switch.
-- With a switch off, the group's constants go back to their base values.
-- An entry with a fourth field also needs that knob to be true (the
-- 2026-09-30 follow-ups: LIVE_PHYSICS_LGM_WALK, LIVE_PHYSICS_WSIM_BUILD,
-- LIVE_PHYSICS_SHELL_LIFE, LIVE_PHYSICS_PILL_RANGE_WU).
--
-- Missing or zero rules fall back to the classic value, so a host that does
-- not send info.rules gets the classic brain.
-- =========================================================================

local C = require("constants")

local M = {}

local floor = math.floor
local ceil  = math.ceil

-- The engine's classic rules (src/bolo/sim_rules.c simRulesClassic).
-- lgm_blast_shape is 2, the classic shape from 2.2.2 (0 before 2.2.2).
local CLASSIC = {
  tank_full_armour = 40, tank_full_shells = 40, tank_reload_ticks = 13,
  shell_damage = 5, shell_speed = 32, shell_life = 8, gunsight_max = 14,
  tree_hide_distance = 768,
  speed_road = 16, speed_grass = 12, speed_forest = 6, speed_river = 3,
  speed_swamp = 3, speed_crater = 3, speed_rubble = 3, speed_boat = 16,
  speed_deep_sea = 3, speed_refuel_base = 16,
  turn_road = 1, turn_grass = 1, turn_forest = 0.5, turn_river = 0.25,
  turn_swamp = 0.25, turn_crater = 0.25, turn_rubble = 0.25, turn_boat = 1,
  turn_deep_sea = 0.5, turn_refuel_base = 1,
  tank_accel_rate = 0.25, tank_brake_rate = 0.25,
  pill_max_armour = 15, pill_attack_ticks = 100, pill_attack_min_ticks = 6,
  pill_cooldown_ticks = 32, pill_repair_amount = 4, pill_range = 2048,
  pill_shell_damage = 1, pill_angry_divisor = 2, building_life = 4, lgm_blast_shape = 2,
  base_full_armour = 90, base_capture_armour = 9, base_regen_ticks = 1000,
  lgm_build_ticks = 20, lgm_cost_road = 2, lgm_cost_building = 2,
  lgm_cost_boat = 20, lgm_cost_pill_new = 4, lgm_cost_mine = 1,
  lgm_gather_trees = 4, lgm_helicopter_speed = 3,
  man_speed_road = 16, man_speed_grass = 16, man_speed_forest = 8,
  man_speed_river = 0, man_speed_swamp = 4, man_speed_crater = 4,
  man_speed_rubble = 4, man_speed_boat = 16, man_speed_deep_sea = 0,
  man_speed_refuel_base = 16,
  -- Shell flight, hits and the push (shells.c, tank.h).
  shell_start_add = 5, pill_fire_length = 8.375, tank_hit_radius = 112,
  tank_slide_step = 32, tank_bump_decay_shift = 2, tank_nudge_iterations = 5,
  -- The builder (lgm.h) and the base refuel (bases.h).
  lgm_cost_repair_building = 1, lgm_arrive_tolerance = 16,
  base_min_armour = 10, base_armour_give = 5,
  base_refuel_armour_ticks = 46, base_refuel_shells_ticks = 7.5,
}
M.CLASSIC = CLASSIC

-- Rules where 0 is a legal live value (a free job, a man who cannot walk
-- a terrain). For every other rule 0 means "not sent" and reads as classic.
local ZERO_OK = {
  lgm_blast_shape = true,
  lgm_cost_road = true, lgm_cost_building = true, lgm_cost_boat = true,
  lgm_cost_pill_new = true, lgm_cost_mine = true,
  man_speed_road = true, man_speed_grass = true, man_speed_forest = true,
  man_speed_river = true, man_speed_swamp = true, man_speed_crater = true,
  man_speed_rubble = true, man_speed_boat = true, man_speed_deep_sea = true,
  man_speed_refuel_base = true,
  speed_road = true, speed_grass = true, speed_forest = true,
  speed_river = true, speed_swamp = true, speed_crater = true,
  speed_rubble = true, speed_boat = true, speed_deep_sea = true,
  speed_refuel_base = true,
  shell_start_add = true, tank_slide_step = true, tank_bump_decay_shift = true,
  lgm_cost_repair_building = true, base_min_armour = true, base_armour_give = true,
}

-- Terrain type -> the speed / man-speed rule that governs it.
local T = C
local SPEED_RULE = {
  [T.T_ROAD] = "speed_road", [T.T_GRASS] = "speed_grass",
  [T.T_FOREST] = "speed_forest", [T.T_RIVER] = "speed_river",
  [T.T_SWAMP] = "speed_swamp", [T.T_CRATER] = "speed_crater",
  [T.T_RUBBLE] = "speed_rubble", [T.T_BOAT] = "speed_boat",
  [T.T_DEEPSEA] = "speed_deep_sea", [T.T_REFBASE] = "speed_refuel_base",
  [T.T_PILLBOX] = "speed_road",   -- brain tables treat a dead pill as road-fast
  [T.T_UNKNOWN] = "speed_grass",  -- unseen tiles assume grass
}
local MAN_RULE = {
  [T.T_ROAD] = "man_speed_road", [T.T_GRASS] = "man_speed_grass",
  [T.T_FOREST] = "man_speed_forest", [T.T_RIVER] = "man_speed_river",
  [T.T_SWAMP] = "man_speed_swamp", [T.T_CRATER] = "man_speed_crater",
  [T.T_RUBBLE] = "man_speed_rubble", [T.T_BOAT] = "man_speed_boat",
  [T.T_DEEPSEA] = "man_speed_deep_sea",
  [T.T_REFBASE] = "man_speed_refuel_base",
}
-- Terrain type -> the turn rule the engine uses on it (bolo_map.c
-- mapGetTurnRate). A pillbox tile we stand on is a dead pill: road, as
-- SPEED_RULE assumes. Building / unknown tiles fall back to road.
local TURN_RULE = {
  [T.T_ROAD] = "turn_road", [T.T_GRASS] = "turn_grass",
  [T.T_FOREST] = "turn_forest", [T.T_RIVER] = "turn_river",
  [T.T_SWAMP] = "turn_swamp", [T.T_CRATER] = "turn_crater",
  [T.T_RUBBLE] = "turn_rubble", [T.T_BOAT] = "turn_boat",
  [T.T_DEEPSEA] = "turn_deep_sea", [T.T_REFBASE] = "turn_refuel_base",
  [T.T_PILLBOX] = "turn_road",
}
-- Fixed order for the "is any turn rule changed" test.
local TURN_RULES = { "turn_road", "turn_grass", "turn_forest", "turn_river",
  "turn_swamp", "turn_crater", "turn_rubble", "turn_boat", "turn_deep_sea",
  "turn_refuel_base" }
M.TURN_RULE = TURN_RULE

-- Fixed iteration order for every per-terrain loop (never pairs()).
local TERRAINS = {}
for tt = 0, 13 do TERRAINS[#TERRAINS + 1] = tt end

-- -------------------------------------------------------------------------
-- The live context: every number the scale functions read.
-- -------------------------------------------------------------------------

local function rule_of(r, name)
  local v = r and r[name]
  if type(v) ~= "number" or v ~= v then return CLASSIC[name] end
  if v < 0 or (v == 0 and not ZERO_OK[name]) then return CLASSIC[name] end
  return v
end

local function pct_of(m, name)
  local v = m and m[name]
  if type(v) ~= "number" or v <= 0 then return 100 end
  return v
end

-- The engine's rounding: tankDamageAmount = (base*dealt*taken*scale + 5e5)
-- / 1e6 with integer division. Against an unknown other side (their dealt
-- or taken) the classic 100 is assumed.
local function engine_hit(dmg, pct)
  return floor((dmg * pct + 50) / 100)
end

--- Build the context from one BrainInfo. Pure: no C writes. `out` is
--- reused when given, so a think allocates nothing here.
function M.context(info, out)
  local r = info and info.rules
  local m = info and info.mods
  local x = out or {}
  for k in pairs(CLASSIC) do x[k] = rule_of(r, k) end
  x.speed_pct  = pct_of(m, "speed")
  x.turn_pct   = pct_of(m, "turn")
  x.accel_pct  = pct_of(m, "accel")
  x.reload_pct = pct_of(m, "reload")
  x.dealt_pct  = pct_of(m, "dealt")
  x.taken_pct  = pct_of(m, "taken")
  -- Armour one enemy or pill shell takes off us, and one of our shells
  -- takes off a classic tank. Never below 1 for scaling.
  x.hit_taken = math.max(1, engine_hit(x.shell_damage, x.taken_pct))
  x.hit_dealt = math.max(1, engine_hit(x.shell_damage, x.dealt_pct))
  -- Our reload in engine ticks: the engine's own figure when sent.
  local rt = info and info.reload_ticks
  if type(rt) == "number" and rt > 0 then
    x.reload = rt
  else
    x.reload = floor((x.tank_reload_ticks * x.reload_pct + 50) / 100)
    if x.reload < 1 then x.reload = 1 end
  end
  -- Shells to kill a full-armour tank / a full pill.
  x.tank_kill_shells = ceil(x.tank_full_armour / x.hit_dealt)
  x.pill_kill_shells = ceil(x.pill_max_armour / x.pill_shell_damage)
  -- The turn rule the TURN entries scale by: the road rule, or with
  -- C.STEER_TERRAIN_TURN the rule of the tile under the tank. The tile is
  -- read only when some turn rule differs from classic; with every turn rule
  -- classic, each terrain's live / classic ratio is 1 and the road rule gives
  -- the same numbers.
  x.turn_rule = "turn_road"
  if C.STEER_TERRAIN_TURN == true and info then
    local changed = false
    for i = 1, #TURN_RULES do
      local k = TURN_RULES[i]
      if x[k] ~= CLASSIC[k] then changed = true end
    end
    local gt = rawget(_G, "get_terrain")
    local mask = rawget(_G, "TERRAIN_MASK")
    if changed and type(gt) == "function" and type(mask) == "number"
       and type(info.tankx) == "number" and type(info.tanky) == "number" then
      local bit = require("bitcompat")
      local tt = bit.band(gt(bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)), mask)
      local rule = TURN_RULE[tt]
      if info.inboat and (tt == T.T_RIVER or tt == T.T_DEEPSEA) then
        rule = "turn_boat"
      end
      if rule then x.turn_rule = rule end
    end
  end
  -- C.STEER_TURN_SPEEDUP: how much faster our turn rate is than our top
  -- speed, both as live / classic. nil unless the turn is the faster one.
  -- Classic rules: both ratios are 1 and this stays nil.
  x.turn_speedup = nil
  if C.STEER_TURN_SPEEDUP == true then
    local tr = x.turn_rule
    local tnum = x[tr] * x.turn_pct * CLASSIC.speed_road
    local tden = CLASSIC[tr] * x.speed_road * x.speed_pct
    if tden > 0 and tnum > tden then x.turn_speedup = tnum / tden end
  end
  return x
end

-- -------------------------------------------------------------------------
-- Scale helpers. Each returns `b` unchanged when num == den (classic), so
-- the constant keeps its exact value and type.
-- -------------------------------------------------------------------------

local function rnd(v) return floor(v + 0.5) end

local function scale_int(b, num, den)
  if num == den or type(b) ~= "number" then return b end
  return rnd(b * num / den)
end

local function scale_f(b, num, den)
  if num == den or type(b) ~= "number" then return b end
  return b * num / den
end

-- Armour in HITS: b armour = b/5 classic hits. Rescaled to the live armour
-- per hit taken. Capped one hit below full so a "low" line can never sit at
-- or above full armour (the bot would never leave the base). A value at or
-- above classic full (40) means "never"; it scales with full instead.
local function a_hits(b, x)
  if type(b) ~= "number" then return b end
  if x.hit_taken == 5 and x.tank_full_armour == 40 then return b end
  if b <= 0 then return b end
  if b >= 40 then return scale_int(b, x.tank_full_armour, 40) end
  local v = rnd(b * x.hit_taken / 5)
  local cap = x.tank_full_armour - x.hit_taken
  if cap < 1 then cap = 1 end
  if v > cap then v = cap end
  return v
end

-- Armour as a FRACTION of full armour (readiness lines).
local function a_full(b, x)
  if x.tank_full_armour == 40 then return b end
  if type(b) ~= "number" then return b end
  local v = scale_int(b, x.tank_full_armour, 40)
  if b <= 40 and v > x.tank_full_armour then v = x.tank_full_armour end
  return v
end

-- Shells as a fraction of full shells. `low` lines cap one below full.
local function s_cap(v, b, x, low)
  if b > 40 then return v end
  local cap = low and (x.tank_full_shells - 1) or x.tank_full_shells
  if cap < 0 then cap = 0 end
  if v > cap then v = cap end
  return v
end
local function s_full(b, x, low)
  if x.tank_full_shells == 40 then return b end
  if type(b) ~= "number" then return b end
  return s_cap(scale_int(b, x.tank_full_shells, 40), b, x, low)
end
-- Shells sized in tank kills (8 classic shells kill a full tank).
local function s_tank(b, x, low)
  if x.tank_kill_shells == 8 and x.tank_full_shells == 40 then return b end
  if type(b) ~= "number" then return b end
  return s_cap(scale_int(b, x.tank_kill_shells, 8), b, x, low)
end
-- Shells sized in pill kills (15 classic shells kill a full pill).
local function s_pill(b, x, low)
  if x.pill_kill_shells == 15 and x.tank_full_shells == 40 then return b end
  if type(b) ~= "number" then return b end
  return s_cap(scale_int(b, x.pill_kill_shells, 15), b, x, low)
end

-- Tank top-speed factor on a terrain: live rule x own speed %.
local function speed_factor(x, rule)
  return x[rule], CLASSIC[rule], x.speed_pct
end
local function scale_speed(b, x, rule, with_pct)
  local live, classic, pct = speed_factor(x, rule)
  if not with_pct then pct = 100 end
  if live == classic and pct == 100 then return b end
  if type(b) ~= "number" then return b end
  return b * live * pct / (classic * 100)
end

-- Turn-time factor: ticks scale with 1 / (turn rule x turn %).
local function scale_turn(b, x, rule)
  local live, classic = x[rule], CLASSIC[rule]
  if live == classic and x.turn_pct == 100 then return b end
  if type(b) ~= "number" then return b end
  return rnd(b * classic * 100 / (live * x.turn_pct))
end

-- Turn-radius speed: a turn taken at the same radius allows a speed that
-- scales with the turn rate (live turn rule x turn %). Float.
local function scale_turn_speed(b, x, rule)
  local live, classic = x[rule], CLASSIC[rule]
  if live == classic and x.turn_pct == 100 then return b end
  if type(b) ~= "number" then return b end
  return b * live * x.turn_pct / (classic * 100)
end
-- The same, rounded to a whole info.speed step and never below 1.
local function scale_turn_speed_int(b, x, rule)
  local v = scale_turn_speed(b, x, rule)
  if v == b or type(v) ~= "number" then return v end
  v = rnd(v)
  if v < 1 then v = 1 end
  return v
end

-- Braking. The engine's brake key takes tank_brake_rate x accel % / 100
-- engine speed off per tick. A term that multiplies info.speed into a stop
-- distance scales by classic brake / live brake; a brake-profile gain
-- (desired speed per wu) scales the other way.
local function brake_num_den(x)
  return CLASSIC.tank_brake_rate * 100, x.tank_brake_rate * x.accel_pct
end
local function scale_brake_dist(b, x)
  local num, den = brake_num_den(x)
  return scale_f(b, num, den)
end
local function scale_brake_gain(b, x)
  local num, den = brake_num_den(x)
  return scale_f(b, den, num)
end
-- The longest stop (from our road top speed) grows as top speed squared
-- over the brake rate. Used for the scan caps, which only grow: a cap is a
-- cost bound, and shrinking it would only cut safety headroom.
local function stop_max_ratio(x)
  local top  = x.speed_road * x.speed_pct
  local ctop = CLASSIC.speed_road * 100
  local num, den = brake_num_den(x)
  return top * top * num, ctop * ctop * den
end
local function scale_stop_cap(b, x)
  local num, den = stop_max_ratio(x)
  if num <= den then return b end
  return scale_f(b, num, den)
end
local function scale_stop_cap_int(b, x)
  local num, den = stop_max_ratio(x)
  if num <= den then return b end
  return scale_int(b, num, den)
end
-- Speed gained per tick on the throttle: tank_accel_rate x accel % / 100.
local function scale_accel(b, x)
  return scale_f(b, x.tank_accel_rate * x.accel_pct, CLASSIC.tank_accel_rate * 100)
end

-- -------------------------------------------------------------------------
-- Per-terrain tables. When the rules differ from classic, each entry fills
-- its own output table in place and returns it, so the same object comes
-- back every think and apply() sees no change. Otherwise the original table
-- object comes back.
-- -------------------------------------------------------------------------

-- One output table per entry. TERRAIN_SPEED and MAP_SPEED share
-- scale_speed_table, so the table is per entry, not per function.
local OUT_TERRAIN_SPEED = {}
local OUT_MAP_SPEED     = {}
local OUT_COST_LAND     = {}
local OUT_MAN_SPEED     = {}
local OUT_ROAD_COST     = {}

local function tbl_classic_speed(x, with_pct)
  if with_pct and x.speed_pct ~= 100 then return false end
  for _, rule in pairs(SPEED_RULE) do
    if x[rule] ~= CLASSIC[rule] then return false end
  end
  return true
end

local function scale_speed_table(b, x, with_pct, out)
  if type(b) ~= "table" or tbl_classic_speed(x, with_pct) then return b end
  for _, tt in ipairs(TERRAINS) do
    local v = b[tt]
    if v ~= nil then
      local rule = SPEED_RULE[tt]
      v = rule and scale_speed(v, x, rule, with_pct) or v
    end
    out[tt] = v
  end
  return out
end

local function man_table(b, x)
  if type(b) ~= "table" then return b end
  local same = true
  for _, rule in pairs(MAN_RULE) do
    if x[rule] ~= CLASSIC[rule] then same = false end
  end
  if same then return b end
  local out = OUT_MAN_SPEED
  for _, tt in ipairs(TERRAINS) do
    local v = b[tt]
    if v ~= nil then
      local rule = MAN_RULE[tt]
      -- Same units as the engine: the live rule replaces the value.
      v = rule and x[rule] or v
    end
    out[tt] = v
  end
  return out
end

-- Route cost ~ 1/speed. Keep the tuned bias: cost x (classic/live speed),
-- normalised so road stays at its tuned cost. Impassable (9999) and
-- dynamic (< 0) entries stay as they are; a terrain whose live speed is 0
-- becomes impassable.
local function cost_entry(v, x, rule)
  if type(v) ~= "number" or v <= 0 or v >= 9999 then return v end
  local live, classic = x[rule], CLASSIC[rule]
  local rl, rc = x.speed_road, CLASSIC.speed_road
  if live == classic and rl == rc then return v end
  if live <= 0 then return 9999 end
  if rl <= 0 then rl = rc end
  return v * (classic / live) * (rl / rc)
end

local function scale_cost_table(b, x)
  if type(b) ~= "table" or tbl_classic_speed(x, false) then return b end
  local out = OUT_COST_LAND
  for _, tt in ipairs(TERRAINS) do
    local v = b[tt]
    if v ~= nil then
      local rule = SPEED_RULE[tt]
      v = rule and cost_entry(v, x, rule) or v
    end
    out[tt] = v
  end
  return out
end

-- Ticks the man needs per tile on grass (16 classic = 256 wu / 16 wu per
-- tick). Scales with classic / live man grass speed. A man who cannot walk
-- grass (live 0) keeps the base: there is no finite number to give.
local function man_grass_ticks(b, x)
  local live = x.man_speed_grass
  if live <= 0 then return b end
  return scale_int(b, CLASSIC.man_speed_grass, live)
end

local function road_cost_table(b, x)
  if type(b) ~= "table" or x.lgm_cost_road == CLASSIC.lgm_cost_road then return b end
  local out = OUT_ROAD_COST
  for _, tt in ipairs(TERRAINS) do
    if b[tt] ~= nil then out[tt] = x.lgm_cost_road else out[tt] = nil end
  end
  return out
end

-- -------------------------------------------------------------------------
-- ENTRIES: { KEY, GROUP, fn(base, x) }. Order is fixed.
-- -------------------------------------------------------------------------

local function direct(rule)
  return function(b, x)
    if x[rule] == CLASSIC[rule] then return b end
    return x[rule]
  end
end
local function ratio_int(rule)
  return function(b, x) return scale_int(b, x[rule], CLASSIC[rule]) end
end
local function ratio_f(rule)
  return function(b, x) return scale_f(b, x[rule], CLASSIC[rule]) end
end

-- shells.c shellLifeTicks: the ticks a pill's shell flies,
-- 1 + floor(shell_life x pill_fire_length) - shell_start_add. Classic 63.
local function pill_shell_ticks(x)
  local t = 1 + floor(x.shell_life * x.pill_fire_length) - x.shell_start_add
  if t < 0 then t = 0 end
  return t
end
local CLASSIC_PILL_SHELL_TICKS = 63

-- The builder blast's reach (util.lgm_open_blast_reach from the live rules):
-- the lgm_blast_shape rule's circle or box, stopped at pill_range. Classic
-- shape 2: 144.
local CLASSIC_BLAST_REACH = 144
local function blast_reach(x)
  local s, r = x.lgm_blast_shape, nil
  if s == 1 then r = C.LGM_BLAST_MAC_BOX_HALF_WU or 128
  elseif s == 2 then r = C.LGM_BLAST_MAC_AREA_RADIUS_WU or 144
  else r = C.LGM_SHELL_KILL_RADIUS_WU or 128 end
  if x.pill_range < r then r = math.max(x.pill_range, 0) end
  return r
end
-- A distance set against the classic reach keeps its margin to the live
-- reach: b + (reach - 144), never below 0.
local function blast_offset(b, x)
  if type(b) ~= "number" then return b end
  local r = blast_reach(x)
  if r == CLASSIC_BLAST_REACH then return b end
  return math.max(0, b + r - CLASSIC_BLAST_REACH)
end

local ENTRIES = {
  -- Full stocks (refuel targets, "base useless" tests, vulnerability).
  { "TANK_FULL_ARMOUR", "ARMOUR", direct("tank_full_armour") },
  { "TANK_FULL_SHELLS", "SHELLS", direct("tank_full_shells") },
  { "VULN_ARMOUR_CAP",  "ARMOUR", direct("tank_full_armour") },

  -- Danger lines: armour counted in hits taken.
  { "ARMOUR_CRITICAL",              "ARMOUR", a_hits },
  { "ARMOUR_LOW",                   "ARMOUR", a_hits },
  { "ARMOUR_MODERATE",              "ARMOUR", a_hits },
  { "ATTACK_PILL_UNSAFE_HP_THRESHOLD", "PILL",
    function(b, x) return scale_int(b, x.pill_max_armour, 15) end },
  { "TANK_COMBAT_FLEE_ARMOUR",      "ARMOUR", a_hits },
  { "ATTACK_RUSH_MIN_ARMOUR",       "ARMOUR", a_hits },
  { "IMMINENT_CAPTURE_MIN_ARMOUR",  "ARMOUR", a_hits },
  { "TANK_COMBAT_MIN_ARMOUR",       "ARMOUR", a_hits },
  { "BASE_STEAL_MIN_ARMOUR",        "ARMOUR", a_hits },
  { "DEFEND_READY_ARMOUR",          "ARMOUR", a_hits },

  -- Readiness lines: armour as a fraction of full.
  { "ARMOUR_COMBAT",                   "ARMOUR", a_full },
  { "ATTACK_PILL_RISKY_ARMOUR",        "ARMOUR", a_full },
  { "ATTACK_PILL_UNSAFE_ARMOUR_FLOOR", "ARMOUR", a_full },
  { "ANGER_WAIT_HIGH_ARMOUR_ARM",      "ARMOUR", a_full },
  { "SQUAD_COMMANDER_MIN_ARMOUR",      "ARMOUR", a_full },
  { "CARRY_APPROACH_MIN_ARMOUR_ONE",   "ARMOUR", a_full },
  { "CARRY_APPROACH_MIN_ARMOUR_MANY",  "ARMOUR", a_full },
  { "PT2_FINISH_LOCK_FLOOR_NONE",      "ARMOUR", a_full },
  { "PT2_FINISH_LOCK_FLOOR_ONE",       "ARMOUR", a_full },
  { "PT2_FINISH_LOCK_FLOOR_MANY",      "ARMOUR", a_full },
  { "SQUAD_REFUEL_OK_ARMOUR",          "ARMOUR", a_full },

  -- Armour lost per pill HP we shoot off (one shell per pill_shell_damage).
  { "ARMOUR_PER_PILL_HP", "ARMOUR",
    function(b, x) return scale_f(b, x.hit_taken, 5 * x.pill_shell_damage) end },
  { "SWERVE_SKIP_ARMOUR_PER_HP", "ARMOUR",
    function(b, x) return scale_f(b, x.hit_taken, 5 * x.pill_shell_damage) end },
  -- Ticks under pill fire before fleeing: survivable hits x pill fire rate.
  { "ENGAGE_MAX_INCOMING_TICKS", "ARMOUR",
    function(b, x)
      local num = x.tank_full_armour * 5 * x.pill_attack_min_ticks
      local den = 40 * x.hit_taken * 6
      return scale_int(b, num, den)
    end },

  -- Shells.
  { "SHELLS_LOW",             "SHELLS", function(b, x) return s_pill(b, x, true) end },
  { "SHELLS_COMBAT",          "SHELLS", function(b, x) return s_full(b, x, false) end },
  { "REFUEL_BASELINE_SHELLS", "SHELLS", function(b, x) return s_full(b, x, false) end },
  { "DEFEND_READY_SHELLS",    "SHELLS", function(b, x) return s_full(b, x, false) end },
  { "AMMO_DEPRIVED_SHELLS",   "SHELLS", function(b, x) return s_full(b, x, true) end },
  { "TANK_COMBAT_MIN_SHELLS", "SHELLS", function(b, x) return s_tank(b, x, true) end },
  { "TANK_COMBAT_FLEE_SHELLS","SHELLS", function(b, x) return s_tank(b, x, true) end },
  { "REFUEL_PER_ENEMY_TANK",  "SHELLS", function(b, x) return s_tank(b, x, false) end },
  { "TANK_SHELL_DAMAGE",      "SHELLS",
    function(b, x) if x.hit_dealt == 5 then return b end return x.hit_dealt end },

  -- Reload.
  { "TTK_TICKS_PER_HIT", "RELOAD",
    function(b, x) return scale_f(b, x.reload, 13 * x.pill_shell_damage) end },
  { "FIRE_HOLD_TICKS", "RELOAD",
    function(b, x) return scale_int(b, x.reload, 13) end },

  -- Pills.
  { "PILLS_MAX_HEALTH",     "PILL", direct("pill_max_armour") },
  { "PILL_REPAIR_AMOUNT",   "PILL", direct("pill_repair_amount") },
  { "PILL_CHAIN_MIN_HP",    "PILL", function(b, x) return scale_int(b, x.pill_max_armour, 15) end },
  { "PPT_HEALTH_THRESHOLD", "PILL", function(b, x) return scale_int(b, x.pill_max_armour, 15) end },
  { "TANK_FINISH_MAX_HP",   "PILL", function(b, x) return scale_int(b, x.pill_max_armour, 15) end },
  { "HEAT_PILL_MIN_HP",     "PILL", function(b, x) return scale_int(b, x.pill_max_armour, 15) end },
  { "HARD_TAKE_MIN_HP",     "PILL", function(b, x) return scale_int(b, x.pill_max_armour, 15) end },
  { "PILL_FIRE_RANGE",      "PILL", ratio_f("pill_range") },
  { "ATTACK_PILL_RANGE",    "PILL", ratio_f("pill_range") },
  { "HARDLINE_ENGAGE_RANGE","PILL", ratio_f("pill_range") },
  -- constants.lua copies PILL_FIRE_RANGE into this at load, so it needs
  -- its own entry to follow the live range.
  { "PLACE_FRONT_TARGET_RANGE", "PILL", ratio_f("pill_range") },
  -- The danger stamp radius in tiles: pill_range / 256 + 1 (9 classic).
  { "PILL_RANGE_MAP", "PILL",
    function(b, x)
      if x.pill_range == 2048 or type(b) ~= "number" then return b end
      return b + floor(x.pill_range / 256) + 1 - 9
    end },
  -- base_shield_v2: the shortest pill interval.
  { "BSV2_IV_MIN", "PILL", direct("pill_attack_min_ticks") },
  -- decoy_getaway: wall damage per pill shell.
  { "DECOY_GETAWAY_PILL_SHELL_DAMAGE", "PILL", direct("pill_shell_damage") },
  -- LIVE_PHYSICS_PILL_RANGE_WU: the sea-cover and shell-source tests use
  -- the engine's pill range in world units (pillbox.h PILLBOX_RANGE).
  { "PILLBOX_RANGE_WU",     "PILL", direct("pill_range"), "LIVE_PHYSICS_PILL_RANGE_WU" },
  -- Anger decay ~ (attack - min) x cooldown ticks (94 x 32 classic).
  { "PILL_ANGER_DECAY", "PILL",
    function(b, x)
      return scale_f(b, (x.pill_attack_ticks - x.pill_attack_min_ticks) * x.pill_cooldown_ticks,
                     (100 - 6) * 32)
    end },

  -- Bases.
  { "BASE_FULL_ARMOUR",    "BASE", direct("base_full_armour") },
  { "BASE_CAPTURE_ARMOUR", "BASE", direct("base_capture_armour") },
  { "BASE_SHELL_DAMAGE",   "BASE", direct("shell_damage") },
  { "BASE_FULL_SHELLS_TO_KILL", "BASE",
    function(b, x)
      if x.base_full_armour == 90 and x.base_capture_armour == 9 and x.shell_damage == 5 then
        return b
      end
      return math.max(1, ceil((x.base_full_armour - x.base_capture_armour) / x.shell_damage))
    end },
  -- 24 = capture 9 + three shells of 5.
  { "BASE_STEAL_MAX_ARMOUR", "BASE",
    function(b, x)
      if x.base_capture_armour == 9 and x.shell_damage == 5 then return b end
      return x.base_capture_armour + rnd((b - 9) * x.shell_damage / 5)
    end },
  { "BASE_MARKUP_STALE",    "BASE", ratio_int("base_regen_ticks") },
  { "BASE_STEAL_OBS_STALE", "BASE", ratio_int("base_regen_ticks") },
  -- base_shield_v2 refuel model (bases.c basesRefueling): ticks between
  -- armour gives and shell gives, and the base armour a give needs
  -- (base_min_armour + base_armour_give, 15 classic).
  { "BSV2_BASE_GIVE_GT",  "BASE", direct("base_refuel_armour_ticks") },
  { "BSV2_SHELL_GIVE_GT", "BASE", direct("base_refuel_shells_ticks") },
  { "BSV2_BASE_GIVE_MIN", "BASE",
    function(b, x)
      if x.base_min_armour == 10 and x.base_armour_give == 5 then return b end
      return x.base_min_armour + x.base_armour_give
    end },

  -- Builder.
  { "LGM_BUILD_TIME",         "LGM", ratio_int("lgm_build_ticks") },
  { "PILL_PLACE_TREE_COST",   "LGM", direct("lgm_cost_pill_new") },
  { "REPAIR_DEAD_MIN_TREES",  "LGM", ratio_int("lgm_cost_pill_new") },
  { "ROAD_RIVER_COST",        "LGM", direct("lgm_cost_road") },
  { "ROAD_BUILD_TERRAIN",     "LGM", road_cost_table },
  { "BASE_SHIELD_BUILD_COST", "LGM", direct("lgm_cost_building") },
  { "BASE_SHIELD_REPAIR_COST", "LGM", direct("lgm_cost_repair_building") },
  -- base_shield_v2: the builder's time on a wall square, build ticks plus
  -- the step on and off (35 = 20 + 15 classic).
  { "BSV2_ONSQUARE_GT", "LGM",
    function(b, x)
      if x.lgm_build_ticks == 20 or type(b) ~= "number" then return b end
      return b + x.lgm_build_ticks - 20
    end },
  -- base_shield_v2's walk speeds: road (also grass, base, boat), forest,
  -- and the slow squares (swamp, crater, rubble).
  { "BSV2_MAN_SPEED_ROAD",   "LGM", direct("man_speed_road") },
  { "BSV2_MAN_SPEED_FOREST", "LGM", direct("man_speed_forest") },
  { "BSV2_MAN_SPEED_SLOW",   "LGM", direct("man_speed_swamp") },
  { "WALL_SHIELD_BUILD_COST", "LGM", direct("lgm_cost_building") },
  { "SEA_BOAT_TREES",         "LGM", direct("lgm_cost_boat") },
  { "SEA_MINE_TREES",         "LGM", direct("lgm_cost_mine") },
  { "SEA_PILL_TREES_TOTAL",   "LGM",
    function(b, x)
      if x.lgm_cost_boat == 20 and x.lgm_cost_mine == 1 then return b end
      return x.lgm_cost_boat + x.lgm_cost_mine
    end },
  { "SEA_TREES_PER_FOREST",   "LGM", direct("lgm_gather_trees") },
  { "MAN_SPEED",              "LGM", man_table },
  -- A dead builder flies back at helicopter speed (3 classic).
  { "ENEMY_LGM_RETURN_TICKS", "LGM",
    function(b, x) return scale_int(b, CLASSIC.lgm_helicopter_speed, x.lgm_helicopter_speed) end },
  -- LIVE_PHYSICS_LGM_WALK: the man's walk estimates that still assumed the
  -- classic speeds. The blessed tile walks at the refuel-base rule (lgm.c).
  -- The C walk sim's own table is pushed in push_c.
  { "MAN_SPEED_BLESSED",                "LGM", direct("man_speed_refuel_base"), "LIVE_PHYSICS_LGM_WALK" },
  { "REPAIR_DEAD_GRASS_TICKS_PER_TILE", "LGM", man_grass_ticks, "LIVE_PHYSICS_LGM_WALK" },
  { "BUILDER_POOL_GRASS_TICKS_PER_TILE","LGM", man_grass_ticks, "LIVE_PHYSICS_LGM_WALK" },
  { "WSIM_DWELL_TICKS_PER_TILE",        "LGM", man_grass_ticks, "LIVE_PHYSICS_LGM_WALK" },
  -- LIVE_PHYSICS_WSIM_BUILD: the world sim's pill-placement dwell stands
  -- for lgm_build_ticks while the man builds.
  { "WSIM_DWELL_BUILD_TICKS", "LGM", ratio_int("lgm_build_ticks"), "LIVE_PHYSICS_WSIM_BUILD" },

  -- Tank speed. TERRAIN_SPEED is our own top speed (rules x own speed %).
  -- MAP_SPEED models ENEMY tanks, whose modifiers we cannot see: rules only.
  -- (With ENEMY_SPEED_OWN_MODS the aim lead multiplies in enemy_speed_scale().)
  { "TERRAIN_SPEED",     "SPEED", function(b, x) return scale_speed_table(b, x, true, OUT_TERRAIN_SPEED) end },
  { "MAP_SPEED",         "SPEED", function(b, x) return scale_speed_table(b, x, false, OUT_MAP_SPEED) end },
  { "TERRAIN_COST_LAND", "SPEED", scale_cost_table },
  { "NAV_TOP_SPEED",     "SPEED", function(b, x) return scale_speed(b, x, "speed_road", true) end },
  { "NAV_CRUISE_SPEED",  "SPEED", function(b, x) return scale_speed(b, x, "speed_road", true) end },

  -- Turn times. x.turn_rule is the road rule, or with STEER_TERRAIN_TURN
  -- the rule of the terrain under the tank (see context()).
  { "SWERVE_TURN_TICKS",           "TURN", function(b, x) return scale_turn(b, x, x.turn_rule) end },
  { "SWERVE_DEFENSIVE_TURN_TICKS", "TURN", function(b, x) return scale_turn(b, x, x.turn_rule) end },
  { "PT2_FINISH_SWERVE_TURN_TICKS", "TURN", function(b, x) return scale_turn(b, x, x.turn_rule) end },
  { "SQUAD_BLITZ_READY_TIMEOUT",   "TURN", function(b, x) return scale_turn(b, x, "turn_swamp") end },
  -- Turn-radius speed caps: speed / turn rate = radius.
  { "NAV_TURN_TOP_SPEED",    "TURN", function(b, x) return scale_turn_speed(b, x, x.turn_rule) end },
  { "NAV_TURN_CRUISE_SPEED", "TURN", function(b, x) return scale_turn_speed(b, x, x.turn_rule) end },
  { "ORBIT_FAST_SPEED",      "TURN", function(b, x) return scale_turn_speed_int(b, x, x.turn_rule) end },
  { "ORBIT_BRAKE_SPEED",     "TURN", function(b, x) return scale_turn_speed_int(b, x, x.turn_rule) end },
  { "SEA_NOGO_SPEED_CAP",    "TURN", function(b, x) return scale_turn_speed_int(b, x, "turn_boat") end },
  { "BOAT_ALIGN_CRAWL",      "TURN", function(b, x) return scale_turn_speed_int(b, x, "turn_boat") end },
  { "KILL_LGM_TURN_DELTA",   "TURN", function(b, x) return scale_turn_speed(b, x, x.turn_rule) end },

  -- Brake and look-ahead distances, brake profiles, throttle gain.
  { "NAV_BRAKE_MULT",           "ACCEL", scale_brake_dist },
  { "NAV_BRAKE_MULT_PRECISE",   "ACCEL", scale_brake_dist },
  { "CLIFF_NAV_LOOK_TICKS",     "ACCEL", scale_brake_dist },
  { "INRANGE_COAST_PER_SPEED",  "ACCEL", scale_brake_dist },
  { "NAV_BRAKE_FACTOR",         "ACCEL", scale_brake_gain },
  { "NAV_BRAKE_FACTOR_PRECISE", "ACCEL", scale_brake_gain },
  { "AP_BRAKE_ZONE_FACTOR",     "ACCEL", scale_brake_gain },
  { "CLIFF_LOOK_MAX_WU",        "ACCEL", scale_stop_cap },
  { "CLIFF_NAV_LOOK_MAX_STEPS", "ACCEL", scale_stop_cap_int },
  { "KILL_LGM_SPEED_DELTA",     "ACCEL", scale_accel },

  -- Shell flight and gunsight.
  { "SHELL_SPEED",             "SHELL", ratio_f("shell_speed") },
  -- The tank hit circle (tank_hit_radius) every shell test reads.
  { "TANK_HIT_RADIUS_WU",      "SHELL", direct("tank_hit_radius") },
  { "TANK_COMBAT_SHELL_SPEED", "SHELL", ratio_f("shell_speed") },
  { "GUNSIGHT_MAX", "SHELL",
    function(b, x)
      if x.gunsight_max == 14 or type(b) ~= "number" then return b end
      return b + (x.gunsight_max - 14)
    end },
  -- LIVE_PHYSICS_SHELL_LIFE: how long a shell flies is shell_life ticks per
  -- map square of range (shells.c shellLifeTicks), so the shell-path steps
  -- and the builder shell gate's horizon scale with live / classic life.
  -- Step length already follows SHELL_SPEED above.
  { "SHELL_MAX_STEPS",         "SHELL", ratio_int("shell_life"), "LIVE_PHYSICS_SHELL_LIFE" },
  -- The pill shell's whole flight (shellLifeTicks), so it follows
  -- pill_fire_length and shell_start_add as well as shell_life.
  { "LGM_SHELL_PREDICT_TICKS", "SHELL",
    function(b, x) return scale_int(b, pill_shell_ticks(x), CLASSIC_PILL_SHELL_TICKS) end,
    "LIVE_PHYSICS_SHELL_LIFE" },

  -- Wall shots (src/bolo/building.c buildingAddItem): a full wall falls on
  -- hit building_life + 1; a half wall has 1..building_life hits left that
  -- the brain cannot see, so it counts the middle, rounded down. Classic
  -- building_life 4: 5 and 2, the old constants. The getaway's wall life is
  -- the rule itself. The C pathfinder's wall shells and cost follow
  -- WALL_HP_FULL from steering.lua M.steer (M.wall_shoot_cost).
  { "WALL_HP_FULL", "WALL",
    function(b, x)
      if x.building_life == 4 or type(b) ~= "number" then return b end
      return x.building_life + 1
    end },
  { "WALL_HP_HALF", "WALL",
    function(b, x)
      if x.building_life == 4 or type(b) ~= "number" then return b end
      return floor((x.building_life + 1) / 2)
    end },
  { "DECOY_GETAWAY_WALL_LIFE", "WALL", direct("building_life") },
  -- base_shield_v2's full wall: building_life + 1 hits, as WALL_HP_FULL.
  { "BSV2_WALL_LIFE", "WALL",
    function(b, x)
      if x.building_life == 4 or type(b) ~= "number" then return b end
      return x.building_life + 1
    end },

  -- The builder blast (src/bolo/internal/lgm.h lgmBlastOpenGroundCatches):
  -- the lgm_blast_shape rule's shape, stopped at pill_range. A value outside
  -- the three shapes plays as the half-square circle (0) in the engine, so
  -- it reads 0 here too. No rule sent reads the classic 2. Classic rules:
  -- shape 2 and pill_range 2048, the base values, so nothing changes.
  -- U.lgm_open_blast_catches reads both. Note: rule_of gives the classic 2
  -- for a value below 0, so a negative value reads as 2 here. No game can
  -- send one: the server keeps the rule in 0 to 2, the wire byte is
  -- unsigned, and the client refuses a rules table out of range.
  { "LGM_BLAST_SHAPE", "BLAST",
    function(b, x)
      local s = x.lgm_blast_shape
      if s == 0 or s == 1 or s == 2 then return s end
      return 0
    end },
  { "LGM_BLAST_PILL_RANGE_WU", "BLAST", direct("pill_range") },
  -- Distances set against the classic reach of 144: the builder-kill fire
  -- checks (kill_lgm.tuning) and base_shield_v2's burst clearance.
  { "LGM_KILL_FIRE_WU",     "BLAST", blast_offset },
  { "KILL_LGM_FIRE_WU",     "BLAST", blast_offset },
  { "LGM_ENGINE_KILL_WU",   "BLAST", blast_offset },
  { "BSV2_BURST_CLEAR_WU",  "BLAST", blast_offset },
}
M.ENTRIES = ENTRIES

-- -------------------------------------------------------------------------
-- State: base values and what this module last wrote.
-- -------------------------------------------------------------------------

local base    = {}   -- KEY -> the value before live scaling
local written = {}   -- KEY -> what apply last wrote (nil = never)

-- What the C pathfinder / world sim last received from here. nil = the
-- configure() defaults, which apply never re-sends while they stay right.
local pushed_cpf_speed = {}
local pushed_cpf_cost  = {}
local pushed_wsim_speed = {}
local pushed_wsim_rules = nil
local pushed_cpf_man = {}   -- terrain type (-1 = blessed) -> last man speed sent
local pushed_cpf_arrive = nil   -- last arrival box sent (nil = classic 16)

--- Forget everything (Brain.open, after cpf/wsim.configure()).
function M.reset()
  for k in pairs(base) do base[k] = nil end
  for k in pairs(written) do written[k] = nil end
  for k in pairs(pushed_cpf_speed) do pushed_cpf_speed[k] = nil end
  for k in pairs(pushed_cpf_cost) do pushed_cpf_cost[k] = nil end
  for k in pairs(pushed_wsim_speed) do pushed_wsim_speed[k] = nil end
  for k in pairs(pushed_cpf_man) do pushed_cpf_man[k] = nil end
  pushed_wsim_rules = nil
  pushed_cpf_arrive = nil
end

local GROUP_KEY = {}
for _, g in ipairs({ "ARMOUR", "SHELLS", "RELOAD", "PILL", "BASE", "LGM",
                     "SPEED", "TURN", "ACCEL", "SHELL", "WALL", "BLAST" }) do
  GROUP_KEY[g] = "LIVE_PHYSICS_" .. g
end

local function group_on(group)
  return C[GROUP_KEY[group]] ~= false
end

-- Push one C table entry only when it differs from what the C side holds.
local function push_table(defaults, x, scale, pushed, setter)
  if type(defaults) ~= "table" or type(setter) ~= "function" then return end
  for _, tt in ipairs(TERRAINS) do
    local d = defaults[tt]
    if d ~= nil then
      local rule = SPEED_RULE[tt]
      local v = d
      if rule and x then v = scale(d, x, rule) end
      local have = pushed[tt]
      if have == nil then have = d end
      if v ~= have then
        setter(tt, v)
        pushed[tt] = v
      end
    end
  end
end

local function speed_with_pct(d, x, rule) return scale_speed(d, x, rule, true) end

local WSIM_CLASSIC = {
  shell_damage = 5, pill_range = 2048, pill_attack_ticks = 100,
  pill_attack_min_ticks = 6, pill_cooldown_ticks = 32, pill_hit_damage = 1,
  shoot_interval = 8, forest_range = 768,
  shell_speed = CLASSIC.shell_speed,
  tank_slide_step = CLASSIC.tank_slide_step,
  tank_bump_decay_shift = CLASSIC.tank_bump_decay_shift,
  tank_nudge_iterations = CLASSIC.tank_nudge_iterations,
  tank_hit_radius = CLASSIC.tank_hit_radius,
  lgm_arrive_tolerance = CLASSIC.lgm_arrive_tolerance,
}
local WSIM_KEYS = { "shell_damage", "pill_range", "pill_attack_ticks",
  "pill_attack_min_ticks", "pill_cooldown_ticks", "pill_hit_damage",
  "shoot_interval", "forest_range", "shell_speed", "tank_slide_step",
  "tank_bump_decay_shift", "tank_nudge_iterations", "tank_hit_radius",
  "lgm_arrive_tolerance" }

local function push_c(x)
  -- x == nil restores the classic defaults (switch turned off).
  local cpf = package.loaded["cpathfinder"]
  local speed_x = (x and group_on("SPEED")) and x or nil
  if cpf and cpf.DEFAULTS then
    push_table(cpf.DEFAULTS.terrain_speed, speed_x, speed_with_pct,
               pushed_cpf_speed, rawget(_G, "cpf_set_terrain_speed"))
    push_table(cpf.DEFAULTS.terrain_cost, speed_x, cost_entry,
               pushed_cpf_cost, rawget(_G, "cpf_set_terrain_cost"))
  end
  -- LIVE_PHYSICS_LGM_WALK: the C LGM walk sim's man speeds (brain_pathfinder.c
  -- lgm_man_speed, classic until pushed). Sent only when a value differs from
  -- what C holds, so classic man rules send nothing.
  local set_man = rawget(_G, "cpf_set_man_speed")
  if type(set_man) == "function" then
    local walk_x = (x and group_on("LGM") and C.LIVE_PHYSICS_LGM_WALK == true) and x or nil
    for _, tt in ipairs(TERRAINS) do
      local rule = MAN_RULE[tt]
      if rule then
        local v = walk_x and walk_x[rule] or CLASSIC[rule]
        local have = pushed_cpf_man[tt]
        if have == nil then have = CLASSIC[rule] end
        if v ~= have then
          set_man(tt, v)
          pushed_cpf_man[tt] = v
        end
      end
    end
    local bv = walk_x and walk_x.man_speed_refuel_base or CLASSIC.man_speed_refuel_base
    local bh = pushed_cpf_man[-1]
    if bh == nil then bh = CLASSIC.man_speed_refuel_base end
    if bv ~= bh then
      set_man(-1, bv)
      pushed_cpf_man[-1] = bv
    end
    -- The arrival box (lgm_arrive_tolerance), with the walk speeds.
    local set_arrive = rawget(_G, "cpf_set_lgm_arrive")
    if type(set_arrive) == "function" then
      local av = walk_x and walk_x.lgm_arrive_tolerance or CLASSIC.lgm_arrive_tolerance
      local ah = pushed_cpf_arrive or CLASSIC.lgm_arrive_tolerance
      if av ~= ah then
        set_arrive(av)
        pushed_cpf_arrive = av
      end
    end
  end
  local ws = package.loaded["cworldsim"]
  if ws and ws.DEFAULTS then
    push_table(ws.DEFAULTS.terrain_speed, speed_x, speed_with_pct,
               pushed_wsim_speed, rawget(_G, "wsim_set_terrain_speed"))
  end
  local set_rules = rawget(_G, "wsim_set_rules")
  if type(set_rules) == "function" then
    local want = WSIM_CLASSIC
    if x and group_on("PILL") then
      want = {
        shell_damage = x.hit_taken, pill_range = x.pill_range,
        pill_attack_ticks = x.pill_attack_ticks,
        pill_attack_min_ticks = x.pill_attack_min_ticks,
        pill_cooldown_ticks = x.pill_cooldown_ticks,
        pill_hit_damage = x.pill_shell_damage,
        shoot_interval = math.max(1, rnd(8 * x.reload / 13)),
        forest_range = x.tree_hide_distance,
        shell_speed = x.shell_speed,
        -- the knockback and the engine push (brainWorldSimSetPushRules)
        tank_slide_step = x.tank_slide_step,
        tank_bump_decay_shift = x.tank_bump_decay_shift,
        tank_nudge_iterations = x.tank_nudge_iterations,
        tank_hit_radius = x.tank_hit_radius,
        lgm_arrive_tolerance = CLASSIC.lgm_arrive_tolerance,
      }
    end
    -- The c-sim's builder arrival (rule x WSIM_LGM_ARRIVE_LEEWAY_MULT 2 in
    -- brain_worldsim.c) follows the arrival box the walk sim gets above.
    local arrive_x = (x and group_on("LGM") and C.LIVE_PHYSICS_LGM_WALK == true) and x or nil
    local arrive = arrive_x and arrive_x.lgm_arrive_tolerance or CLASSIC.lgm_arrive_tolerance
    if want.lgm_arrive_tolerance ~= arrive then
      local copy = {}
      for k, v in pairs(want) do copy[k] = v end
      copy.lgm_arrive_tolerance = arrive
      want = copy
    end
    local have = pushed_wsim_rules or WSIM_CLASSIC
    local differ = false
    for _, k in ipairs(WSIM_KEYS) do
      if want[k] ~= have[k] then differ = true end
    end
    if differ then
      set_rules(want)
      pushed_wsim_rules = want
    end
  end
end

local X = {}   -- the reused context

--- C.ENEMY_SPEED_OWN_MODS: the factor an enemy tank's terrain speed caps
--- (C.MAP_SPEED, rules only) take so they also follow OUR speed modifier, on
--- the assumption every tank has the same one (Rule Roulette). The brain
--- cannot read another tank's modifiers. nil at speed 100 or a switch off.
function M.enemy_speed_scale()
  if C.LIVE_PHYSICS ~= true or C.ENEMY_SPEED_OWN_MODS ~= true
     or not group_on("SPEED") then
    return nil
  end
  local pct = X.speed_pct
  if type(pct) ~= "number" or pct == 100 then return nil end
  return pct / 100
end

--- C.STEER_TURN_SPEEDUP: the factor (> 1) our turn rate beats our top speed
--- by this think, or nil (classic rules, a slower turn, or a switch off).
--- The A* cost of a path through one wall for the C pathfinder:
--- C.WALL_SHOOT_COST (tuned at 5 shots a wall) scaled by C.WALL_HP_FULL / 5.
--- Classic rules: C.WALL_SHOOT_COST itself.
function M.wall_shoot_cost()
  local full, cost = C.WALL_HP_FULL, C.WALL_SHOOT_COST
  if full == 5 or type(full) ~= "number" or type(cost) ~= "number" then return cost end
  return rnd(cost * full / 5)
end

function M.turn_speedup()
  if C.LIVE_PHYSICS ~= true or C.STEER_TURN_SPEEDUP ~= true
     or not group_on("TURN") then
    return nil
  end
  return X.turn_speedup
end

--- Rewrite the physics constants in C from this think's info.
function M.apply(info)
  local on = C.LIVE_PHYSICS == true
  if not on and next(written) == nil then return end
  local x = on and M.context(info, X) or nil
  for i = 1, #ENTRIES do
    local e = ENTRIES[i]
    local key = e[1]
    local cur = C[key]
    if cur ~= nil then
      local w = written[key]
      -- Someone else wrote this constant since our last write: that is the
      -- new base. With written empty, cur is taken as the base, so it must
      -- never be one of the OUT_* tables. That holds because each
      -- Brain.open runs in a fresh Lua state (luabrainshandler.c), so
      -- M.reset never runs while C still holds a scaled table.
      if w == nil or cur ~= w then base[key] = cur end
      local b = base[key]
      local v = b
      if x and group_on(e[2]) and (e[4] == nil or C[e[4]] == true) then
        v = e[3](b, x)
      end
      if v ~= cur then C[key] = v end
      if not on then
        written[key] = nil
      else
        written[key] = v
      end
    end
  end
  push_c(x)
end

return M
