-- =========================================================================
-- setup_water.lua -- C.SETUP_NO_WATER (Andrew, 2026-12-16; hvm19 g45 p0).
--
-- "it's not ideal a standoff is in water ... we should avoid this situation
-- somehow. ideally have it build roads on all tiles from setup to standoff
-- beforehand? otherwise just reject it".
--
-- hvm19 g45 p0 (brain 23106): the standoff point for pill #14 was on land,
-- but the setup point (the approach point, ATTACK_APPROACH_OFFSET behind the
-- standoff) was on river. The tank parked in a boat at the setup point for
-- 877 brain ticks, then planned another river setup, took 10 damage and got
-- stuck. STANDOFF_NO_WATER checks the standoff / engage / shoot spots only,
-- never the setup point or the leg from the setup point to the standoff.
--
-- The leg: the squares on the straight line from the setup point to the
-- standoff point, both ends included, sampled every LEG_STEP tiles. With the
-- knob on:
--   * A leg square on BOAT or DEEPSEA (or off the map): the spot is
--     rejected (the spot sweep skips it, pill take v2 prices it out, a take
--     that has it bans the angle and plans again).
--   * More than C.SETUP_RIVER_ROAD_MAX river squares: rejected the same way.
--   * 1..SETUP_RIVER_ROAD_MAX river squares: the spot costs
--     C.SETUP_RIVER_PENALTY more (spot sweep, Lua and C, and pill take v2's
--     ranking), so a spot with a land leg wins when there is one. When the
--     take still has river on its leg, the tank parks at the setup point and
--     the builder roads those squares (nearest the tank first). The wait
--     starts only when the tank is parked there with roads still to build,
--     and lasts at most C.SETUP_ROAD_WAIT_TICKS. It ends early, with the
--     angle banned and a new plan, when the builder is dead, cannot reach
--     the next square, or the trees run short.
-- The road job is the leg's river squares past the tank's square, nearest
-- the tank first. The tank's own square is never in it: on a river setup
-- square the tank parks in its boat, and the engine builds no road under a
-- tank in a boat (lgm.c LGM_ROAD_REQUEST). The builder goes out from the
-- parked boat (builder.lua sends setup_road above its in-boat bail); with
-- the road done the tank drives off its boat onto the road.
--
-- A TANK WITH NO BOAT (Andrew, 2026-12-16, hvm19 g45 p0 brain 86300, REFIT
-- refit_riversetup_g45): the setup point (130.94,138.84) was on the river
-- square (130,138) and the tank had no boat. It drove into the river, stopped
-- 60 wu from the setup point and turned slowly to face the pill (a tank turns
-- slowly in river). The arrival check waited for the facing, the stuck
-- detector fired first, escape_water replaced the take and the pill lived.
-- The river also drains shells every tick (tank.c tankInWater), so a tank
-- with no boat must never wait in it. With the knob on:
--   * land_setup: a setup point on a river square, for a tank not in a boat,
--     moves along the leg towards the standoff (the same LEG_STEP samples) to
--     the first sample on a square a tank can stand on that is not water.
--     With none, the point stays: the boat / road design above owns it (a
--     tank may still board a boat on its way; refit_watersetup_g45_on).
--     River squares left on the leg past the new point are roaded by the
--     arrival logic below, with the tank parked on land. Called each tick of
--     the approach step, so it covers every source of the setup point.
--   * attack.lua runs the arrival logic on distance + stopped, before the
--     facing test, and a tank with no boat that stalls on a river square
--     short of the setup point gets the same move, else a reject + new plan.
--   * goal._sw_shore marks a take that drives a tank with no boat out of the
--     river to a land setup; init.lua's escape_water does not replace that
--     take while it routes.
--
-- Logs: SETUP_WATER (reject / road start / road done / wait end / land_setup).
-- With the knob off, nothing here is called.
-- =========================================================================
local C = require("constants")
local U = require("util")
local print2 = require("print2")

local floor, ceil, sqrt, max = math.floor, math.ceil, math.sqrt, math.max

local M = {}

-- Leg sample spacing, tiles. The C sweep (gh_attack.c setup_leg_cost) uses
-- the same spacing and the same arithmetic, so the two sweeps agree.
local LEG_STEP = 0.25
M.LEG_STEP = LEG_STEP

-- The distinct squares on the line (ax, ay) -> (sx, sy) (float tiles), in
-- order from (ax, ay). len: the line length when the caller knows it exactly
-- (the sweep passes ATTACK_APPROACH_OFFSET so the sample count matches C).
function M.leg_squares(ax, ay, sx, sy, len)
  if not len then
    local dx, dy = sx - ax, sy - ay
    len = sqrt(dx * dx + dy * dy)
  end
  local n = max(1, ceil(len / LEG_STEP - 1e-9))
  local out, seen = {}, {}
  for i = 0, n do
    local t = i / n
    local mx = floor(ax + (sx - ax) * t)
    local my = floor(ay + (sy - ay) * t)
    local k = my * 256 + mx
    if not seen[k] then
      seen[k] = true
      out[#out + 1] = { mx, my }
    end
  end
  return out
end

-- Classify a leg. skip_mx/skip_my: a square left out (the tank's own).
-- Returns hard (bool), river (list of {mx, my}), why (hard reason or nil).
function M.classify(squares, skip_mx, skip_my, ttype)
  ttype = ttype or U.ttype
  local river = {}
  for _, q in ipairs(squares) do
    local mx, my = q[1], q[2]
    if not (mx == skip_mx and my == skip_my) then
      if not U.in_map(mx, my) then return true, river, "off_map" end
      local tt = ttype(mx, my)
      if tt == C.T_BOAT then return true, river, "boat" end
      if tt == C.T_DEEPSEA then return true, river, "deep_sea" end
      if tt == C.T_RIVER then river[#river + 1] = q end
    end
  end
  return false, river, nil
end

-- Spot sweep cost of the leg of a spot at (cx, cy) on bearing (ux, uy)
-- (unit vector pill -> spot). The setup point is ATTACK_APPROACH_OFFSET
-- further out. Returns nil (reject the spot) or the penalty (0 for a land
-- leg). ttype: the sweep's terrain lookup.
function M.spot_cost(cx, cy, ux, uy, ttype)
  local off = C.ATTACK_APPROACH_OFFSET or 2.25
  local sq = M.leg_squares(cx + ux * off, cy + uy * off, cx, cy, off)
  local hard, river = M.classify(sq, nil, nil, ttype)
  if hard then return nil end
  local n = #river
  if n == 0 then return 0 end
  if n > (C.SETUP_RIVER_ROAD_MAX or 3) then return nil end
  return C.SETUP_RIVER_PENALTY or 150
end

-- The goal's leg now: setup point (approach) -> standoff point.
local function goal_leg(goal)
  local sfx = goal.standoff_fx or (goal.standoff_mx and goal.standoff_mx + 0.5)
  local sfy = goal.standoff_fy or (goal.standoff_my and goal.standoff_my + 0.5)
  local afx = goal.approach_fx or (goal.approach_mx and goal.approach_mx + 0.5)
  local afy = goal.approach_fy or (goal.approach_my and goal.approach_my + 0.5)
  if not (sfx and sfy and afx and afy) then return nil end
  return M.leg_squares(afx, afy, sfx, sfy), afx, afy, sfx, sfy
end

local function sq_list(l)
  local t = {}
  for i, q in ipairs(l or {}) do t[i] = string.format("(%d,%d)", q[1], q[2]) end
  return table.concat(t, ",")
end

local function is_water(tt)
  return tt == C.T_RIVER or tt == C.T_BOAT or tt == C.T_DEEPSEA
end

-- A tank with no boat and a setup point on a river square: move the setup
-- point along the leg towards the standoff to the first sample on a land
-- square a tank can enter (approach_nudge.blocked_reason). With no land
-- sample on the leg it does nothing. Returns true when it moved the point. why: the caller's reason
-- for the log ("setup" each tick, "stall" on a river stall).
function M.land_setup(goal, info, world, now, why)
  if not C.SETUP_NO_WATER then return false end
  if not info or info.inboat then return false end
  local sq, afx, afy, sfx, sfy = goal_leg(goal)
  if not sq then return false end
  if U.ttype(floor(afx), floor(afy)) ~= C.T_RIVER then return false end
  local AN = require("approach_nudge")
  local dx, dy = sfx - afx, sfy - afy
  local len = sqrt(dx * dx + dy * dy)
  local n = max(1, ceil(len / LEG_STEP - 1e-9))
  local nfx, nfy, kind
  for i = 1, n - 1 do
    local px, py = afx + dx * i / n, afy + dy * i / n
    local mx, my = floor(px), floor(py)
    if U.in_map(mx, my) and not is_water(U.ttype(mx, my))
       and not AN.blocked_reason(world, info, mx, my) then
      nfx, nfy, kind = px, py, "line"
      break
    end
  end
  if not nfx then return false end
  print2(string.format("SETUP_WATER t=%d land_setup why=%s pill=(%d,%d) old=(%.2f,%.2f) new=(%.2f,%.2f) kind=%s standoff=(%.2f,%.2f) tank=(%d,%d)",
    now, tostring(why), goal.mx or -1, goal.my or -1, afx, afy, nfx, nfy, kind, sfx, sfy,
    bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)))
  -- fast_setup.lua compares the approach with its saved S point; keep that
  -- link when the moved point was S (as approach_nudge does).
  local fs = goal._fs_appr
  if fs and fs.sfx == goal.approach_fx and fs.sfy == goal.approach_fy then
    fs.sfx, fs.sfy = nfx, nfy
  end
  goal.approach_fx, goal.approach_fy = nfx, nfy
  goal.approach_mx = U.mclamp(floor(nfx))
  goal.approach_my = U.mclamp(floor(nfy))
  goal._sw = nil
  goal._sw_shore = true
  goal._approach_last_progress = now
  goal._approach_last_dist = nil
  return true
end

-- At the plan -> approach step: a leg that can never be used (boat / deep
-- sea / too much river). Returns nil (fine) or the reason string.
function M.plan_reject(goal)
  local sq = goal_leg(goal)
  if not sq then return nil end
  local hard, river, why = M.classify(sq)
  if hard then return why end
  if #river > (C.SETUP_RIVER_ROAD_MAX or 3) then
    return string.format("river_%d>%d", #river, C.SETUP_RIVER_ROAD_MAX or 3)
  end
  return nil
end

-- The road job's next square: the unroaded leg river square nearest the
-- tank. nil when every leg square is land now.
local function next_square(sw, tmx, tmy)
  local best, bd = nil, nil
  for _, q in ipairs(sw.squares) do
    if U.ttype(q[1], q[2]) == C.T_RIVER then
      local dx, dy = q[1] - tmx, q[2] - tmy
      local d = dx * dx + dy * dy
      if not bd or d < bd then best, bd = q, d end
    end
  end
  return best
end

-- Called when the tank is parked at the setup point (attack.lua approach
-- arrival). Returns:
--   "go"     -- the leg is land (or the knob work is done): carry on
--   "hold"   -- roads still to build, the wait goes on: stay parked
--   "reject", why -- ban this angle and plan again
-- Keeps its state on goal._sw (keyed by the setup and standoff points).
function M.arrival(state, world, info, goal, now)
  local sq, afx, afy, sfx, sfy = goal_leg(goal)
  if not sq then return "go" end
  local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  local sw = goal._sw
  if not (sw and sw.afx == afx and sw.afy == afy and sw.sfx == sfx and sw.sfy == sfy) then
    -- Road only the leg past the tank's square (the tank parks within half
    -- a square of the setup point, so its square can be the setup square
    -- or the next one).
    local from = 1
    for i, q in ipairs(sq) do
      if q[1] == tmx and q[2] == tmy then from = i + 1 end
    end
    local rest = {}
    for i = from, #sq do rest[#rest + 1] = sq[i] end
    local hard, river, why = M.classify(rest, tmx, tmy)
    if hard then return "reject", why end
    if #river > (C.SETUP_RIVER_ROAD_MAX or 3) then
      return "reject", string.format("river_%d>%d", #river, C.SETUP_RIVER_ROAD_MAX or 3)
    end
    sw = { afx = afx, afy = afy, sfx = sfx, sfy = sfy, squares = river,
           start = nil, tmx = tmx, tmy = tmy }
    goal._sw = sw
    if #river == 0 then sw.done = true; return "go" end
  end
  if sw.done then return "go" end
  local q = next_square(sw, sw.tmx, sw.tmy)
  if not q then
    sw.done = true
    state._sw_road = nil
    print2(string.format("SETUP_WATER t=%d road_done pill=(%d,%d) squares=%s waited=%d",
      now, goal.mx, goal.my, sq_list(sw.squares), sw.start and (now - sw.start) or 0))
    return "go"
  end
  if not sw.start then
    sw.start = now
    print2(string.format("SETUP_WATER t=%d road_start pill=(%d,%d) setup=(%.2f,%.2f) standoff=(%.2f,%.2f) tank=(%d,%d) river=%s trees=%d wait_max=%d",
      now, goal.mx, goal.my, afx, afy, sfx, sfy, tmx, tmy, sq_list(sw.squares),
      info.trees or 0, C.SETUP_ROAD_WAIT_TICKS or 400))
  end
  -- Early ends: the builder is dead, the trees run short, or he cannot
  -- reach the next square.
  if info.man_status == C.LGM_DEAD then return "reject", "builder_dead" end
  local left = 0
  for _, s in ipairs(sw.squares) do
    if U.ttype(s[1], s[2]) == C.T_RIVER then
      left = left + ((C.ROAD_BUILD_TERRAIN or {})[C.T_RIVER] or 2)
    end
  end
  local B = require("builder")
  local need = left + B.road_tree_reserve(state, world, info)
  if info.man_status == C.LGM_INTANK and (info.trees or 0) < need then
    return "reject", string.format("trees_%d<%d", info.trees or 0, need)
  end
  if info.man_status == C.LGM_INTANK then
    local rc = sw.reach
    if not (rc and rc.mx == q[1] and rc.my == q[2]) then
      rc = { mx = q[1], my = q[2], ok = B._lgm_can_reach(info, q[1], q[2]) }
      sw.reach = rc
    end
    if not rc.ok then return "reject", string.format("unreachable_(%d,%d)", q[1], q[2]) end
  end
  if now - sw.start > (C.SETUP_ROAD_WAIT_TICKS or 400) then
    return "reject", string.format("wait_%d", now - sw.start)
  end
  state._sw_road = { mx = q[1], my = q[2], tick = now }
  return "hold"
end

-- builder.lua: the road order for the setup leg, or nil. Asked only while
-- attack.lua holds the tank at the setup point (state._sw_road fresh).
function M.builder_order(state, info, now)
  local r = state._sw_road
  if not r or now - (r.tick or -1e9) > 1 then return nil end
  if U.ttype(r.mx, r.my) ~= C.T_RIVER then return nil end
  return r.mx, r.my
end

return M
