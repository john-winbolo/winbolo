-- fwd_bias common -- the arena behind tests/scenario/fwd_bias_*.scenario.lua.
--
-- A/B MEASUREMENT of C.BUILDER_FORWARD_BIAS (constants.lua comment): farm
-- rows price a forest AHEAD of the tank at x0.7 trip cost and one BEHIND it at
-- x1.5, and on slow terrain the road tile may be picked up to 2 route tiles
-- ahead. The intent: the man works ahead of the tank, so he is back in it
-- sooner. Each arena has an _off twin that is the same arena with
-- cfg=BUILDER_FORWARD_BIAS=false; run both with the same seeds and compare.
--
-- THE FIELD. The map is a stub (one start pond, one base at (139,126)), so
-- the whole field is painted here: grass over x 94..145, y 114..138, deep
-- sea all round it. The tank is put on START (104,126) facing east, the base
-- 35 tiles east is NEUTRAL, and capturing it is the drive. Capture trips run
-- at full speed (LGM_PACE_ONLY_CHASING), so a man out on an errand chases a
-- moving tank -- which is what makes "where he went" cost something.
--
-- SCENES (FWD_SCENE, set by the arena file):
--   S1   2x2 forest clumps every 6 tiles along the route, alternating 4-5
--        rows north and south of it, from 5 tiles behind START to the base.
--   S2A  one 2x3 forest clump AHEAD: 5-6 tiles east of START, 2-4 rows south.
--   S2B  the same clump BEHIND: 5-6 tiles west of START, 2-4 rows south.
--   S3   no forest; a SWAMP band x 114..123 across the whole field height,
--        so the route has to cross 10 tiles of slow terrain, and 16 trees.
--   M1   ahead vs behind ON THE MOVE: 8 trees (no farming) until the tank
--        reaches x 115, then 2. One 2x2 clump behind it (111..112,
--        123..124) and one a little farther ahead (118..119, 128..129).
--        Measured: both clumps sit 2 rows off the route, so the pool farms
--        them at 8 trees already, before the cut; with the knob on the
--        cheaper ahead row clears the score floor sooner and the man is
--        sent out earlier.
--   M2A/M2B  S2A / S2B with the clump at x 117 / x 106 and the stock cut
--        to 2 at x 112: a lone forest ahead / behind, decided on the move.
-- S1/S2 start with 2 trees, so the farm rows are live from the first tick.
-- The pool farms while trees are under its reserve (4), so one trip (+4
-- trees) per drive is the normal count.
--
-- TRIALS. FWD_TRIALS (8) measured drives per round, after an unmeasured
-- trial 0: on the first drive after the field is painted the pool lists no
-- forest at all (cands=0 the whole way), on every later one it does. Between trials the man is recalled (a
-- scenario reset, not bot behaviour), the field is repainted and the base
-- handed back to neutral.
--
-- PRODUCTION BRAIN. Without -brain-debug the server loads the stripped
-- brains/GoalHunter/opt/ copy. Stage a freshly stripped opt/ (strip.sh)
-- or the run measures whatever opt/ was last committed.
--
-- MEASURES, per trial, from the engine (game.tank / game.builder), in hook
-- ticks (100 a second), logged as two "FWD trial" lines:
--   arrive  ticks from the teleport to the base captured (timeout = TRIAL_MAX)
--   trips   times the man left the tank; out = his ticks out in all
--   wait    ticks the man was out AND the tank did not move
--   still   ticks the tank did not move at all
--   trees   trees the tank gained; dead = man deaths; tdead = tank deaths
--   ahead/behind  trips whose turn-round point (going -> returning) was east /
--                 west of the tank at that tick; dx = mean (man x - tank x)
--                 there, in tiles
--   road    road tiles in the swamp band at the capture (S3)
--   band    ticks from the tank entering the swamp band to leaving it (S3)
--
-- The verdict is always PASS once every trial ran (a measurement, not a
-- check); FAIL only when the arena could not set itself up.

local OUR_BRAIN = "../brains/GoalHunter/init.lua"
local PINS = "cfg=TANK_COMBAT_ENABLED=false;cfg=STRATEGIC_PLACE_ENABLED=false"
local P0 = 0
local BASE_XY = { 139, 126 }
local POND = { 116, 126 }
local START = { 104, 126 }
local FIELD = { 94, 114, 145, 138 }      -- x0, y0, x1, y1
local BAND = { 114, 123 }                -- S3 swamp columns
local TRIAL_MAX = 9000
local SETTLE = 40
local RECALL_MAX = 3000

local function opt(name, dflt)
  local v = _G[name]
  if v == nil then return dflt end
  return v
end

local function tokens()
  local t = PINS
  if opt("FWD_OFF", false) then t = t .. ";cfg=BUILDER_FORWARD_BIAS=false" end
  return t
end

local function clump(g, x0, y0, w, h, T)
  g.fill_rect(x0, y0, x0 + w - 1, y0 + h - 1, T.forest)
end

local SCENES = {
  S1 = { trees = 2, plant = function(g, T)
    local north = true
    for x = 99, 135, 6 do
      clump(g, x, north and 121 or 130, 2, 2, T)
      north = not north
    end
  end },
  S2A = { trees = 2, plant = function(g, T) clump(g, 109, 128, 2, 3, T) end },
  S2B = { trees = 2, plant = function(g, T) clump(g, 98, 128, 2, 3, T) end },
  -- MOVING variants: 8 trees (over the reserve, so no farming) until the
  -- tank first reaches column DROP_X, then 2 -- the farm decision is made
  -- on the move, with a travel direction, not on the standing start.
  -- M1: at the drop the tank is at x 115 with one clump BEHIND (111..112,
  -- 123..124: ~146 deg, 3.6 tiles) and one AHEAD (118..119, 128..129:
  -- ~35 deg, 4.3 tiles). Off: the nearer one behind; on: x1.5 vs x0.7.
  M1 = { trees = 8, drop_x = 115, plant = function(g, T)
    clump(g, 111, 123, 2, 2, T)
    clump(g, 118, 128, 2, 2, T)
  end },
  M2A = { trees = 8, drop_x = 112, plant = function(g, T) clump(g, 117, 128, 2, 3, T) end },
  M2B = { trees = 8, drop_x = 112, plant = function(g, T) clump(g, 106, 128, 2, 3, T) end },
  S3 = { trees = 16, plant = function(g, T)
    g.fill_rect(BAND[1], FIELD[2], BAND[2], FIELD[4], T.swamp)
  end },
}

local phase, phase_at = "spawn", 0
local trial = 0
local bi = nil
local J = nil
local res = {}

function on_setup(g)
  for i = 1, g.num_bases() do
    local b = g.base(i)
    if b and b.x == BASE_XY[1] and b.y == BASE_XY[2] then bi = i end
  end
  g.set_team(P0, 0)
end

function on_choose_start(g, p)
  if p == P0 then return 1 end
  return nil
end

local function scene() return SCENES[opt("FWD_SCENE", "S1")] end

local function paint(g, tk)
  local T = g.TERRAIN
  g.fill_rect(FIELD[1], FIELD[2], FIELD[3], FIELD[4], T.grass)
  scene().plant(g, T)
  -- the spawn pond stays sea while the tank still floats on it
  if tk.boat and tk.mx == POND[1] and tk.my == POND[2] then
    g.set_tile(POND[1], POND[2], T.deep_sea)
  end
end

local function begin(g, tick)
  g.teleport(P0, START[1], START[2], 64)
  g.set_boat(P0, false)
  g.set_speed(P0, 0)
  g.set_base_owner(bi, g.NEUTRAL)
  g.set_stocks(P0, { trees = scene().trees, mines = 0,
                     shells = g.rule("tank_full_shells"),
                     armour = g.rule("tank_full_armour") })
  local tk = g.tank(P0)
  J = { t0 = tick, trips = 0, out = 0, wait = 0, still = 0, trees = 0,
        dead = 0, tdead = 0, ahead = 0, behind = 0, dxs = 0, ndx = 0,
        band_in = nil, band_out = nil, pwx = nil, pwy = nil,
        ptrees = scene().trees, pstate = "in_tank", ptdead = false,
        pond = false }
  g.log(string.format("FWD trial %d start t=%d scene=%s off=%s", trial, tick,
    opt("FWD_SCENE", "S1"), tostring(opt("FWD_OFF", false))))
end

local function finish(g, tick, why)
  local T = g.TERRAIN
  local road = 0
  if opt("FWD_SCENE", "S1") == "S3" then
    for x = BAND[1], BAND[2] do
      for y = FIELD[2], FIELD[4] do
        if g.map_tile(x, y) == T.road then road = road + 1 end
      end
    end
  end
  local arrive = tick - J.t0
  local band = (J.band_in and J.band_out) and (J.band_out - J.band_in) or -1
  local dx = J.ndx > 0 and J.dxs / J.ndx or 0
  g.log(string.format("FWD trial %d end %s arrive=%d trips=%d out=%d wait=%d still=%d trees=%d",
    trial, why, arrive, J.trips, J.out, J.wait, J.still, J.trees))
  g.log(string.format("FWD trial %d more dead=%d tdead=%d ahead=%d behind=%d dx=%.1f road=%d band=%d",
    trial, J.dead, J.tdead, J.ahead, J.behind, dx, road, band))
  if trial == 0 then return end
  res[#res + 1] = string.format("%s%d", why == "cap" and "" or "T", arrive)
end

local function track(g, tick, tk)
  local b = g.builder(P0)
  local st = b and b.state or "in_tank"
  if st == "going" and J.pstate == "in_tank" then J.trips = J.trips + 1 end
  if st == "dead" and J.pstate ~= "dead" then J.dead = J.dead + 1 end
  if st == "returning" and J.pstate == "going" and b then
    local d = b.mx - tk.mx
    if d > 0 then J.ahead = J.ahead + 1 elseif d < 0 then J.behind = J.behind + 1 end
    J.dxs = J.dxs + d; J.ndx = J.ndx + 1
  end
  local out = (st == "going" or st == "returning")
  if out then J.out = J.out + 1 end
  if tk.dead and not J.ptdead then J.tdead = J.tdead + 1 end
  J.ptdead = tk.dead
  local moved = (J.pwx == nil) or tk.wx ~= J.pwx or tk.wy ~= J.pwy
  if not moved and not tk.dead then
    J.still = J.still + 1
    if out then J.wait = J.wait + 1 end
  end
  J.pwx, J.pwy = tk.wx, tk.wy
  local sc = scene()
  if sc.drop_x and not J.dropped and not tk.dead and tk.mx >= sc.drop_x then
    J.dropped = tick
    g.set_stocks(P0, { trees = 2 })
  end
  if tk.trees > J.ptrees then J.trees = J.trees + (tk.trees - J.ptrees) end
  J.ptrees = tk.trees
  J.pstate = st
  if not tk.dead then
    if not J.band_in and tk.mx >= BAND[1] then J.band_in = tick end
    if J.band_in and not J.band_out and tk.mx > BAND[2] then J.band_out = tick end
  end
  if not J.pond and not (tk.mx == POND[1] and tk.my == POND[2]) then
    J.pond = true
    g.set_tile(POND[1], POND[2], g.TERRAIN.grass)
  end
end

function on_tick(g, tick)
  if phase == "spawn" then
    if tick >= 2 then
      phase, phase_at = "wait_tank", tick
      local us, err = g.spawn_bot{ slot = P0, name = "Runner", brain = OUR_BRAIN,
                                   team = 0, start = 1, init = g.init_tokens(tokens()) }
      if us == nil then verdict(false, "spawn_bot failed: " .. tostring(err)) end
      g.log("FWD tokens " .. tokens())
    end
    return
  end
  local tk = g.tank(P0)
  if not tk then return end
  if phase == "wait_tank" then
    if bi == nil then verdict(false, "no base at (139,126)"); return end
    if tick - phase_at >= 60 and not tk.dead then
      trial = 0       -- trial 0 is a warm-up: logged, not counted
      phase, phase_at = "prep", tick
    end
    return
  end
  if phase == "prep" then
    local b = g.builder(P0)
    local st = b and b.state or "in_tank"
    if st ~= "in_tank" and tick - phase_at < RECALL_MAX then
      if st == "going" then g.builder_recall(P0) end
      return
    end
    if tk.dead then return end
    paint(g, tk)
    g.set_base_owner(bi, g.NEUTRAL)
    phase, phase_at = "settle", tick
    return
  end
  if phase == "settle" then
    if tick - phase_at >= SETTLE then
      begin(g, tick)
      phase, phase_at = "run", tick
    end
    return
  end
  if phase == "run" then
    track(g, tick, tk)
    local base = g.base(bi)
    local why = nil
    if base and base.owner == P0 and tick - J.t0 > 20 then why = "cap"
    elseif tick - J.t0 >= TRIAL_MAX then why = "timeout" end
    if base and base.owner == P0 and tick - J.t0 <= 20 then
      g.set_base_owner(bi, g.NEUTRAL)
    end
    if why then
      finish(g, tick, why)
      if trial >= opt("FWD_TRIALS", 8) then
        phase = "done"
        verdict(true, string.format("%s off=%s arrive [%s]", opt("FWD_SCENE", "S1"),
          tostring(opt("FWD_OFF", false)), table.concat(res, " ")))
      else
        trial = trial + 1
        phase, phase_at = "prep", tick
      end
    end
  end
end
