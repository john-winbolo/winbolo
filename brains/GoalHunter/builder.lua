local bit = require('bitcompat')
-- =========================================================================
-- GoalHunter/builder.lua — LGM / build-action decision layer
--
-- Separates builder logic from tank goal logic.  Each tick the tank goal
-- sets a builder mode (set_mode), then decide() resolves what build command
-- (if any) to issue.
--
-- Builder modes:
--   "suppressed"    — LGM stays in tank (combat, emergency flee, rescue LGM)
--   "gather"        — proactively farm trees before executing a plan that
--                     needs them (e.g. repair/capture pill)
--   "opportunistic" — grab forest tiles that are right on our path, road
--                     ahead when trees allow (refuel, capture base, travel)
--   "infrastructure"— road ahead of current path (explore)
--   "repair_nearby" — dispatch LGM to nearest repairable friendly pill, then
--                     road ahead (holding position)
--
-- Priority within decide():
--   1. Water emergency (build road under self when drowning) — always, mode-bypasses
--   2. suppressed → nil
--   3. gather + trees < need_trees → farm on-path (FARM_GATHER_RADIUS), else nil
--      (block road building until stocked: don't burn LGM time on roads mid-gather)
--   4. gather (stocked) + opportunistic → on-path farm (FARM_OPPORTUNISTIC_RADIUS,
--      trees < TREE_OPPORTUNISTIC_MAX only)
--   5. infrastructure / repair_nearby → road ahead
-- =========================================================================

local C      = require("constants")
local U      = require("util")
-- attack.clear_attack_goal is the standard "drop whatever goal is active"
-- helper (it wipes ANY kind, not just attacks); the place_pill gate breaker
-- below uses it. No cycle: attack.lua requires neither builder nor goals.
local attack = require("attack")
local danger = require("danger")
local threat = require("threat")   -- coverage_at, for the dispatch trigger
-- The builder POOL: side-quests for the man, arbitrated separately from the
-- tank's goal. No cycle -- builder_pool requires neither builder nor goals.
local bpool  = require("builder_pool")
local log    = require("logger")
local PF     = require("pathfinder")
local cpf    = require("cpathfinder")   -- tank-travel ETA for b.reserve_eta
local print2 = require("print2")
local viz    = require("viz")
local BSV2   = require("base_shield_v2")   -- C.BASE_SHIELD_V2_* (2026-12-06)
local CKB    = require("capture_keep_builder")   -- C.CAPTURE_KEEP_BUILDER (2026-12-13)

local M = {}

-- lgm_walk_from_tank(info, smx, smy, dmx, dmy) -> ticks (-1 = stuck /
-- unreachable). The builder walk sim from the tank's square (smx, smy) to
-- (dmx, dmy), destination blessed. cpf_lgm_travel_ticks_map starts the man on
-- the CENTRE of the square; the engine puts him down at the tank's world
-- position moved 16 WU toward the job (lgm.c lgmApplyStartOffset,
-- danger.lgm_start_pos). Near a pocket in the buildings that start point
-- decides whether the greedy walk gets through (builder_pool.lgm_trip,
-- 20261204_221649 bot1 t=8322). Same rule as lgm_trip: a centre walk that
-- succeeds keeps its number; one that fails is walked again from the real
-- start. Only when (smx, smy) is the tank's own square.
-- C.LGM_TRIP_REAL_START false (MAST / KEEL): the centre walk only (old rule).
local function lgm_walk_from_tank(info, smx, smy, dmx, dmy)
  local ticks = cpf_lgm_travel_ticks_map(smx, smy, dmx, dmy, dmx, dmy, 2000, 150)
  if C.LGM_TRIP_REAL_START and (ticks == nil or ticks < 0)
     and type(cpf_lgm_travel_ticks) == "function"
     and smx == bit.rshift(info.tankx, 8) and smy == bit.rshift(info.tanky, 8) then
    local sx, sy = danger.lgm_start_pos(info, dmx, dmy)
    ticks = cpf_lgm_travel_ticks(sx, sy, dmx * 256 + 128, dmy * 256 + 128,
                                 dmx, dmy, 2000, 150)
  end
  return ticks
end
M._lgm_walk_from_tank = lgm_walk_from_tank   -- unit tests (test_bp_lgm_trip_start.lua)

-- place_urgency is gone. It existed only to raise the LGM build-danger gate,
-- and that gate is now neutralised (LGM_DANGER_YOLO) -- it sampled a straight
-- line the builder does not walk, against a danger field built for tanks, and
-- being shot at closed it permanently. The two scores in danger.lua make that
-- judgement with better information. state._place_urgency is a DIFFERENT thing
-- (a 0..1 search-radius scalar in goals.lua) and survives.

-- C.STRATEGIC_PLACE_DURING_ATTACK_PILL (bug fix 2026-12-05, 20261205_131558
-- bcb bot1 t=20945): true when the blitz window `win` must NOT refuse a new
-- pill -- a pill is aboard and the tank is outside PILL_FIRE_RANGE of the
-- blitz pill. bot1 carried 2 pills through 350 ticks of plan_position /
-- approach on #3 from 16+ tiles out and placed neither. Knob off, no window,
-- or the pill's square unknown: false (the window refuses, as before).
function M.blitz_build_exempt(state, world, info, win)
  if not C.STRATEGIC_PLACE_DURING_ATTACK_PILL or not win then return false end
  if (info.carried_pills or 0) < 1 then return false end
  local p = world and world.pills and world.pills[win.pill]
  if not (p and p.mx) then return false end
  local r = C.PILL_FIRE_RANGE or 8
  local dx = info.tankx / 256 - (p.mx + 0.5)
  local dy = info.tanky / 256 - (p.my + 0.5)
  return dx * dx + dy * dy > r * r
end

-- New-pill tile check during and just after a blitz (2026-09-25 evening).
-- M.place_tile_check(state, world, info, tx, ty, now, no_block_all) -> reason, detail | nil
--   "blitz_active"  C.BLITZ_NO_BUILD_ACTIVE: squad.blitz_window is open (we
--                   are in a blitz, or left one that is still running).
--                   Recorded case: bot3 yielded at t=4002 (STEAL_YIELD) and
--                   sent the man to (123,141) at t=4003; he died at t=4004.
--   "not_behind"    C.PLACE_PILL_BEHIND_ONLY: the window is open and the tile
--                   is on the pill's side of the tank:
--                   dot(tile - tank, pill - tank) > 0.
--   "man_path"      C.PLACE_PILL_MAN_PATH_SAFE: a tile on the man's straight
--                   walk (tank tile excluded, target included) is inside
--                   PILL_FIRE_RANGE of a live hostile/neutral pill, or a live
--                   blitz shot line (ours or an ally's) crosses it. Every
--                   tile counts, forest too: forest in that fire is fatal.
--   nil             place it. All three knobs off = always nil.
-- no_block_all = true skips the "blitz_active" test (guard_build_spot: both
-- its callers already refuse the whole drop in a blitz window, so a
-- per-candidate "blitz_active" would only hide the man-path / behind rejects).
-- No new numbers: PILL_FIRE_RANGE, the shot lines, and one sample per tile
-- (max(|dx|,|dy|) steps).
function M.place_tile_check(state, world, info, tx, ty, now, no_block_all)
  -- BUILDER_SEND_CERTAIN_DEATH_ONLY: "man_path" is a refusal about fire (pill
  -- range, blitz shot lines), so it is off; the send asks
  -- danger.lgm_certain_death instead. "blitz_active" and "not_behind" stay.
  local man_path_on = C.PLACE_PILL_MAN_PATH_SAFE
                      and not C.BUILDER_SEND_CERTAIN_DEATH_ONLY
  if not (C.BLITZ_NO_BUILD_ACTIVE or C.PLACE_PILL_BEHIND_ONLY or man_path_on) then
    return nil
  end
  if not (state and world and info and tx and ty) then return nil end
  now = now or state.tick or 0
  local sq = require("squad")
  local self_pn = info.player_number or -1
  local win = (C.BLITZ_NO_BUILD_ACTIVE or C.PLACE_PILL_BEHIND_ONLY)
              and sq.blitz_window(state, world, now, self_pn) or nil
  if win and C.BLITZ_NO_BUILD_ACTIVE and not no_block_all
     and not M.blitz_build_exempt(state, world, info, win) then
    return "blitz_active", string.format("pill=#%s cmdr=p%s %s", tostring(win.pill),
      tostring(win.cmdr), win.live and "live" or "left")
  end
  local tfx, tfy = info.tankx / 256, info.tanky / 256
  if win and C.PLACE_PILL_BEHIND_ONLY then
    local p = world.pills and world.pills[win.pill]
    if p and p.mx then
      local dot = (tx + 0.5 - tfx) * (p.mx + 0.5 - tfx) + (ty + 0.5 - tfy) * (p.my + 0.5 - tfy)
      if dot > 0 then
        return "not_behind", string.format("pill=#%s (%d,%d) dot=%.2f", tostring(win.pill), p.mx, p.my, dot)
      end
    end
  end
  if man_path_on then
    local r = C.PILL_FIRE_RANGE or 8
    local r2 = r * r
    -- The pill list and the shot lines are the same for every tile this
    -- tick (a scan asks for many tiles), so build them once per tick.
    local pc = state._ptc_cache
    if not (pc and pc.tick == now and pc.world == world) then
      local danger_pills = {}
      for pid, p in pairs(world.pills or {}) do
        if (p.owner == "hostile" or p.owner == "neutral") and not p.in_tank
           and (p.health or 0) > 0 and p.mx then
          danger_pills[#danger_pills + 1] = { pid, p.mx, p.my }
        end
      end
      pc = { tick = now, world = world, pills = danger_pills,
             lines = sq.blitz_shot_lines_raw(state, world, now, self_pn) }
      state._ptc_cache = pc
    end
    local danger_pills, lines = pc.pills, pc.lines
    local SMm = (lines and require("spot_margin")) or nil
    local smx, smy = math.floor(tfx), math.floor(tfy)
    local dx, dy = tx - smx, ty - smy
    local n = math.max(math.abs(dx), math.abs(dy))
    for i = 1, n do
      local cx = smx + math.floor(dx * i / n + 0.5)
      local cy = smy + math.floor(dy * i / n + 0.5)
      for j = 1, #danger_pills do
        local d = danger_pills[j]
        local ex, ey = cx - d[2], cy - d[3]
        if ex * ex + ey * ey <= r2 then
          return "man_path", string.format("path tile (%d,%d) in range of pill #%s (%d,%d) dist=%.2f<=%d",
            cx, cy, tostring(d[1]), d[2], d[3], math.sqrt(ex * ex + ey * ey), r)
        end
      end
      if lines then
        for _, ln in ipairs(lines) do
          if SMm.seg_square_dist(ln.pmx + 0.5, ln.pmy + 0.5, ln.fx, ln.fy, cx, cy) <= 0 then
            return "man_path", string.format("path tile (%d,%d) on %s shot line (%.2f,%.2f)->pill(%d,%d)",
              cx, cy, ln.who, ln.fx, ln.fy, ln.pmx, ln.pmy)
          end
        end
      end
    end
  end
  return nil
end

-- Panic guard-pill spot search. Shared by builder's in-combat guard drop AND
-- goals.lua's offensive_build (eval_place_pill_strategic) so the two can't drift —
-- they were duplicated and one stayed farthest-first while the other was fixed.
-- NEAREST-first ±45° from the threat: 1 tile out, then 2, ... both offsets per
-- ring (+45 then -45). Grass/road (tier 1, instant build) is preferred over
-- swamp/rubble/crater (tier 2, LGM paves first); each spot must be placeable,
-- wall-free, and LGM-reachable. Take the closest grass/road and stop; fall back
-- to the closest tier-2 only if no grass/road is reachable in range.
-- Returns best_mx, best_my, best_tier (nil if none) + cands (every spot
-- considered: { mx, my, dist, aoff, rej, tier }) for the panic_build viz.
-- `state` is optional and used only for the blocked-tile skip: a spot the
-- place_pill gate breaker (decide() below) gave up on is held in state.blocked
-- for PLACE_GIVEUP_BLOCK_TICKS, and pick_goal drops any pool candidate sitting on
-- one. offensive_build FIREs its goal before the strategic scan can offer an
-- alternative, so without this check it keeps electing the abandoned tile,
-- pick_goal throws away the only pool-8 candidate, and placement offers NOTHING
-- for the whole 600-tick block — where the scan path would just take the
-- next-best spot. Rejecting it here lets the spiral fall through to its next
-- candidate (and to tier 2) the same way any other rejection does.
-- Spacing class for a candidate tile: how badly it crowds a pill we already
-- have. Nothing is ever REJECTED for spacing -- the class is a ranking key,
-- because dying with pills aboard is worse than a badly spaced pill.
--
--   1 clear       nothing beside it            (chebyshev >= MIN_PILL_GAP)
--   2 diagonal    corner-to-corner only        (|dx| == 1 and |dy| == 1)
--   3 orthogonal  directly N/S/E/W             (|dx| + |dy| == 1)
--
-- WORST relationship over every nearby pill wins: one pill diagonally and
-- another orthogonally makes the tile orthogonal. The (0,0) case cannot arise
-- -- is_placeable already refuses a tile with world.pill_at set.
--
-- Counts DEPLOYED friendly/allied pills at ANY health: a nearly-dead pill still
-- occupies ground, so health is the wrong question here (unlike the support
-- veto, where hp decides whether the pill can still do the guarding job). Also
-- counts state._place_trip when set -- a builder walking out to place has not
-- put its pill on the map yet, and on the tick it returns from a harvest a
-- panic search can run while that tile is still empty.
local SPACE_CLEAR, SPACE_DIAG, SPACE_ORTHO = 1, 2, 3

function M.spacing_class(world, state, cx, cy)
  local gap   = C.PANIC_BUILD_MIN_PILL_GAP or 2
  local worst = SPACE_CLEAR
  local near_mx, near_my, near_dx, near_dy
  local function consider(pmx, pmy)
    if U.cdist(cx, cy, pmx, pmy) >= gap then return end
    -- Strictly inside the gap, and never on the pill (is_placeable already
    -- refuses a tile carrying world.pill_at), so this is a 1-tile neighbour:
    -- orthogonal if it shares an edge, diagonal if only a corner.
    local cls = (math.abs(cx - pmx) + math.abs(cy - pmy) == 1)
                and SPACE_ORTHO or SPACE_DIAG
    -- Worst wins. Strictly-greater keeps near_* pointing at the FIRST pill of
    -- the worst class seen, which is what the log should name.
    if cls > worst then
      worst = cls
      near_mx, near_my, near_dx, near_dy = pmx, pmy, cx - pmx, cy - pmy
    end
  end
  for _, p in pairs((world and world.pills) or {}) do
    if (p.owner == "friendly" or p.owner == "allied")
       and not p.in_tank then
      consider(p.mx, p.my)
    end
  end
  local trip = state and state._place_trip
  if trip and trip.mx then consider(trip.mx, trip.my) end
  return worst, near_mx, near_my, near_dx, near_dy
end

local SPACE_NAME = { "clear", "diagonal", "orthogonal" }
M.SPACE_NAME = SPACE_NAME

-- Nearest-first ±45° guard-spot spiral. Candidates are ranked
--     terrain tier  >  spacing class  >  distance
-- terrain first because a tier-2 spot means the builder PAVES before it builds,
-- and that delay can cost the pill outright when we are panicking; distance
-- last, so a clear spot at ring 5 beats a diagonal one at ring 1.
--
-- ONE pass with six (tier, class) slots, not one pass per class: the walk sim
-- is the expensive part and the guard drop runs this every tick during
-- attack_tank, so re-walking the spiral per class would multiply it. Candidates
-- are visited nearest-first, so the first to occupy a slot is the nearest of
-- its kind -- same result, no repeated sims.
--
-- Sim ON SLOT ENTRY, never deferred: a candidate must pass the walk sim to
-- occupy a slot, and one that fails leaves the slot open for the next of its
-- class. Deferring would let a stored-but-unreachable candidate block the
-- genuinely reachable one two rings out, dropping the search to a worse class
-- than it had to take. Worst case is every candidate simmed -- 10, which is
-- exactly what this function already did before spacing existed.
function M.guard_build_spot(world, info, tmx, tmy, threat_mx, threat_my, state)
  local aim = U.aim_at(info.tankx, info.tanky, U.m2w(threat_mx), U.m2w(threat_my))
  local cands = {}
  local blocked = state and state.blocked or nil
  local now_blk = state and state.tick or 0
  -- Live blitz shot lines (C.PILL_PLACE_AVOID_BLITZ_LINE; nil = off / no
  -- blitz, and then nothing below changes): a guard pill must not stand on our
  -- own or a squadmate's line to the blitz pill. squad is loaded long before
  -- builder (attack requires it), so this require is only a table read.
  local sq = require("squad")
  local blitz_lines = state and sq.blitz_shot_lines(state, world, now_blk, info.player_number)
  -- slot[tier][class] = { cx, cy }
  local slot = { {}, {} }
  local n_class = { 0, 0, 0 }
  local done = false
  for dist = C.DEFENSIVE_BUILD_MIN_DIST, C.DEFENSIVE_BUILD_MAX_DIST do
    for _, aoff in ipairs({ C.DEFENSIVE_BUILD_ANGLE_OFFSET, -C.DEFENSIVE_BUILD_ANGLE_OFFSET }) do
      local angle = (aim + aoff) % 256
      local rad   = angle * (math.pi * 2 / 256)
      local dx, dy = math.sin(rad), -math.cos(rad)
      local cx = U.mclamp(math.floor(tmx + dx * dist + 0.5))
      local cy = U.mclamp(math.floor(tmy + dy * dist + 0.5))
      local rej, tier, cls = nil, nil, nil
      local blk_until = blocked and blocked[cy * C.MAP_W + cx] or nil
      -- New-pill tile check (M.place_tile_check; nil with its knobs off).
      local tchk = state and M.place_tile_check(state, world, info, cx, cy, now_blk, true) or nil
      local on_line = blitz_lines and not (blk_until and now_blk < blk_until)
                      and U.is_placeable(cx, cy, world)
                      and sq.tile_on_blitz_line(world, blitz_lines, cx, cy, now_blk) or nil
      if blk_until and now_blk < blk_until then
        rej = "blocked"
      elseif not U.is_placeable(cx, cy, world) then
        rej = "not_placeable"
      elseif on_line then
        rej = "blitz_line"
        local ln = on_line
        print2(string.format("PLACE_BLITZ_LINE t=%d site=guard_spot tile=(%d,%d) on %s line (%.2f,%.2f)->pill(%d,%d) -> next spot",
          now_blk, cx, cy, ln.who, ln.fx, ln.fy, ln.pmx, ln.pmy))
      elseif tchk then
        rej = tchk
      else
        local tt = U.ttype(cx, cy)
        if tt == C.T_GRASS or tt == C.T_ROAD then tier = 1
        elseif tt == C.T_SWAMP or tt == C.T_RUBBLE or tt == C.T_CRATER then tier = 2
        else rej = "needs_clearing" end
        if tier and PF.wall_hp_between(tmx, tmy, cx, cy) ~= 0 then rej = "wall_between"; tier = nil end
        if tier then
          -- Cheap first: classify before paying for the walk sim, and skip the
          -- sim entirely for a class whose slot is already filled.
          cls = M.spacing_class(world, state, cx, cy)
          if slot[tier][cls] then
            rej = "slot_taken"
          -- Real LGM reachability (walk sim, bless the dest so a tier-2 spot
          -- we'll pave isn't itself rejected). Catches water-locked spits a
          -- straight-line corridor check missed. C.LGM_TRIP_REAL_START: a
          -- centre walk that fails is walked again from the real start.
          elseif lgm_walk_from_tank(info, tmx, tmy, cx, cy) == -1 then
            rej = "unreachable"; tier = nil
          else
            slot[tier][cls] = { cx, cy }
            n_class[cls] = n_class[cls] + 1
          end
        end
      end
      cands[#cands + 1] = { mx = cx, my = cy, dist = dist, aoff = aoff,
                            rej = rej, tier = tier, space = cls }
      -- Nothing later can beat a tier-1 clear spot under this ordering.
      if slot[1][SPACE_CLEAR] then done = true; break end
    end
    if done then break end
  end
  local best_cx, best_cy, best_tier, best_cls
  for tier = 1, 2 do
    for cls = SPACE_CLEAR, SPACE_ORTHO do
      local s = slot[tier][cls]
      if s and not best_cx then
        best_cx, best_cy, best_tier, best_cls = s[1], s[2], tier, cls
      end
    end
  end
  if best_cx and BRAIN_DEBUG_MODE then
    local _, nmx, nmy, ndx, ndy = M.spacing_class(world, state, best_cx, best_cy)
    print2(string.format(
      "SPACING t=%d class=%s spot=(%d,%d) tier=%d nearest_pill=(%s,%s) dx=%s dy=%s"
      .. " (clear=%d diagonal=%d orthogonal=%d considered)",
      now_blk, SPACE_NAME[best_cls] or "?", best_cx, best_cy, best_tier,
      tostring(nmx), tostring(nmy), tostring(ndx), tostring(ndy),
      n_class[1], n_class[2], n_class[3]))
  end
  return best_cx, best_cy, best_tier, cands, best_cls
end

-- C.PANIC_DROP_BASE_GUARD (Andrew 2026-12-15, hvm15 g04 p0 t=90441: "why
-- didn't it put a pill to the right of b7?"). The guard drop's +-45 degree
-- search never reaches the squares beside our own base when the base is off
-- the threat line. These three functions add them.
--
-- base_guard_base: the nearest friendly base within
-- PANIC_DROP_BASE_GUARD_TANK_DIST (Chebyshev) of the tank square, ties to
-- the lower base id (pairs order is not fixed). nil with the knob off.
function M.base_guard_base(world, tmx, tmy)
  if not C.PANIC_DROP_BASE_GUARD then return nil end
  local reach = C.PANIC_DROP_BASE_GUARD_TANK_DIST or 4
  local best, bd
  for id, b in pairs(world.bases or {}) do
    if b.owner == "friendly" and b.mx and b.my then
      local d = math.max(math.abs(b.mx - tmx), math.abs(b.my - tmy))
      if d <= reach and (not bd or d < bd or (d == bd and id < best.id)) then
        best, bd = { id = id, mx = b.mx, my = b.my }, d
      end
    end
  end
  return best
end

-- base_guard_order: every square within PANIC_DROP_BASE_GUARD_RADIUS
-- (Chebyshev) of the base, not the base square, DEFENSIVE_BUILD_MIN_DIST..
-- MAX_DIST from the tank (euclid, rounded, as firefight_spot_order), ordered
-- by how far its bearing from the base is off the bearing base -> threat
-- (the square that guards the base and faces the enemy first), then the
-- nearer to the tank, then the position (the order is fixed run to run).
-- Pure: no world reads.
function M.base_guard_order(bmx, bmy, tmx, tmy, emx, emy)
  local r = C.PANIC_DROP_BASE_GUARD_RADIUS or 2
  local lo, hi = C.DEFENSIVE_BUILD_MIN_DIST or 1, C.DEFENSIVE_BUILD_MAX_DIST or 5
  local face = math.atan2(emy - bmy, emx - bmx)
  local list = {}
  for dy = -r, r do
    for dx = -r, r do
      if dx ~= 0 or dy ~= 0 then
        local cx, cy = U.mclamp(bmx + dx), U.mclamp(bmy + dy)
        local td = math.floor(math.sqrt((cx - tmx) ^ 2 + (cy - tmy) ^ 2) + 0.5)
        if td >= lo and td <= hi then
          local off = math.abs(math.atan2(cy - bmy, cx - bmx) - face)
          if off > math.pi then off = 2 * math.pi - off end
          -- Whole thousandths of a degree: mirrored squares tie exactly.
          local deg = math.floor(math.deg(off) * 1000 + 0.5) / 1000
          list[#list + 1] = { mx = cx, my = cy, deg = deg, td = td }
        end
      end
    end
  end
  table.sort(list, function(a, b)
    if a.deg ~= b.deg then return a.deg < b.deg end
    if a.td ~= b.td then return a.td < b.td end
    if a.my ~= b.my then return a.my < b.my end
    return a.mx < b.mx
  end)
  return list
end

-- base_guard_spot: the guard drop square by the base, or nil. The same
-- checks as guard_build_spot (blocked, placeable, blitz line, tile check,
-- terrain tier, wall between, builder walk) and the same (tier, spacing
-- class) slots, the walk sim on slot entry; candidates come in
-- base_guard_order. accept (optional, the builder's send check): a square
-- it turns down leaves its slot open. Returns cx, cy, tier, base, cands
-- (every square looked at, with rej).
function M.base_guard_spot(world, info, tmx, tmy, threat_mx, threat_my, state, accept, base)
  base = base or M.base_guard_base(world, tmx, tmy)
  if not base then return nil end
  local blocked = state and state.blocked or nil
  local now_blk = state and state.tick or 0
  local sq = require("squad")
  local blitz_lines = state and sq.blitz_shot_lines(state, world, now_blk, info.player_number)
  local slot = { {}, {} }
  local cands = {}
  for _, c in ipairs(M.base_guard_order(base.mx, base.my, tmx, tmy, threat_mx, threat_my)) do
    local cx, cy = c.mx, c.my
    local rej, tier, cls = nil, nil, nil
    local blk_until = blocked and blocked[cy * C.MAP_W + cx] or nil
    if blk_until and now_blk < blk_until then
      rej = "blocked"
    elseif not U.is_placeable(cx, cy, world) then
      rej = "not_placeable"
    elseif blitz_lines and sq.tile_on_blitz_line(world, blitz_lines, cx, cy, now_blk) then
      rej = "blitz_line"
    elseif state and M.place_tile_check(state, world, info, cx, cy, now_blk, true) then
      rej = "tile_check"
    else
      local tt = U.ttype(cx, cy)
      if tt == C.T_GRASS or tt == C.T_ROAD then tier = 1
      elseif tt == C.T_SWAMP or tt == C.T_RUBBLE or tt == C.T_CRATER then tier = 2
      else rej = "needs_clearing" end
      if tier and PF.wall_hp_between(tmx, tmy, cx, cy) ~= 0 then rej = "wall_between"; tier = nil end
      if tier then
        cls = M.spacing_class(world, state, cx, cy)
        if slot[tier][cls] then
          rej = "slot_taken"
        elseif lgm_walk_from_tank(info, tmx, tmy, cx, cy) == -1 then
          rej = "unreachable"; tier = nil
        elseif accept and not accept(cx, cy) then
          rej = "send_check"; tier = nil
        else
          slot[tier][cls] = { cx, cy }
        end
      end
    end
    cands[#cands + 1] = { mx = cx, my = cy, deg = c.deg, td = c.td, rej = rej, tier = tier, space = cls }
    if slot[1][SPACE_CLEAR] then break end
  end
  for tier = 1, 2 do
    for cls = SPACE_CLEAR, SPACE_ORTHO do
      local s = slot[tier][cls]
      if s then return s[1], s[2], tier, base, cands end
    end
  end
  return nil, nil, nil, base, cands
end

-- C.BUILDER_FIREFIGHT_SPOT (Andrew 2026-12-11, hvm1211 g06 bot2 t14992):
-- under tank fire the emergency drop (goal._place_forced) kept one spot
-- between our tank and the enemy, and the send check refused it 97 ticks in
-- a row (shell_will_hit) while the tank lost 20 armour. Andrew: "at ~30
-- degrees off from directly behind the line from enemy tank to our tank is
-- usually pretty safe".
--
-- firefight_spot_order: every square around the tank from
-- DEFENSIVE_BUILD_MIN_DIST to DEFENSIVE_BUILD_MAX_DIST (euclid, rounded),
-- ordered by how far its bearing is from BUILDER_FIREFIGHT_SPOT_ANGLE_DEG off
-- "behind" (the bearing enemy -> our tank, carried on past the tank), in
-- BUILDER_FIREFIGHT_SPOT_BAND_DEG bands (Andrew 2026-12-11): band =
-- floor(|angle - 30| / 15), so band 0 is 15..45 degrees off behind, then
-- outwards on both sides, the side toward the enemy last. Inside a band the
-- nearer square comes first (2 away at 27 degrees beats 5 away at 31), then
-- the angle, then the position (the order is fixed run to run). Band width
-- 0: the old pure angle order. Pure: no world reads.
function M.firefight_spot_order(tmx, tmy, emx, emy)
  local behind = U.aim_at_f(emx, emy, tmx, tmy)
  local want = C.BUILDER_FIREFIGHT_SPOT_ANGLE_DEG or 30
  local lo, hi = C.DEFENSIVE_BUILD_MIN_DIST or 1, C.DEFENSIVE_BUILD_MAX_DIST or 5
  local band_w = C.BUILDER_FIREFIGHT_SPOT_BAND_DEG or 0
  local list = {}
  for dy = -hi, hi do
    for dx = -hi, hi do
      local d = math.floor(math.sqrt(dx * dx + dy * dy) + 0.5)
      if d >= lo and d <= hi then
        local a = U.aim_at_f(tmx, tmy, tmx + dx, tmy + dy)
        local off = (a - behind) % 256
        if off >= 128 then off = off - 256 end
        local deg = math.abs(off) * 360 / 256
        list[#list + 1] = { mx = U.mclamp(tmx + dx), my = U.mclamp(tmy + dy), dist = d,
                            deg = deg, key = math.abs(deg - want),
                            band = band_w > 0 and math.floor(math.abs(deg - want) / band_w + 1e-9)
                                   or math.abs(deg - want) }
      end
    end
  end
  table.sort(list, function(a, b)
    if a.band ~= b.band then return a.band < b.band end
    if a.dist ~= b.dist then return a.dist < b.dist end
    if math.abs(a.key - b.key) > 1e-6 then return a.key < b.key end
    if a.my ~= b.my then return a.my < b.my end
    return a.mx < b.mx
  end)
  return list
end

-- firefight_enemy: the nearest visible enemy tank (state.perc.enemy_tanks,
-- the same list the offensive / panic build reads), as { mx, my }, or nil.
function M.firefight_enemy(state, info)
  local best, bd = nil, math.huge
  for _, et in ipairs((state.perc and state.perc.enemy_tanks) or {}) do
    if et.mx and et.my and (et.dist or 0) < bd then best, bd = et, et.dist or 0 end
  end
  return best
end

-- firefight_spot: the first square in firefight_spot_order that a pill can go
-- on (the guard-spot tests: not blocked, placeable, the new-pill tile check,
-- grass / road / swamp / rubble / crater, no wall between, no mine, not in
-- the map-edge band, not on a blitz line, the builder can walk there) AND
-- that the send checks pass (refuse(site, x, y) false: the enemy-tank
-- keep-out, the pill shot hold, the certain-death check). skip_mx/skip_my:
-- a square not to send (nil: none). Returns mx, my, deg, n_tried, rej or
-- nil, nil, nil, n_tried, rej. rej.checked / rej.from / rej.of: the squares
-- looked at this tick, the sweep cursor they started at, the sweep length.
--
-- Per-tick cap (Andrew 2026-12-11): at most BUILDER_FIREFIGHT_SPOT_MAX_PER_TICK
-- squares a tick. The first BUILDER_FIREFIGHT_SPOT_TOP_EVERY_TICK squares of
-- the order (both 30-degree lines, nearest) are looked at EVERY tick. The
-- rest of the cap walks the other squares in a shuffled order, each square
-- once per sweep; a cursor (state._ff_cur) carries on next tick. A fixed
-- order aliased with a pill's fire period (a 96-square list at 12 a tick =
-- an 8-tick sweep = a pill's 16-game-tick shot gap): the one square that
-- cleared between shots was never looked at on the tick it cleared. The
-- cursor resets (new shuffle) when our tank or the enemy tank changes
-- square and after a square is sent; a new sweep also gets a new shuffle.
-- The shuffle is a private Park-Miller stream (state._ff_rng) seeded from
-- state.replan_draw (the Brain.open draw from the brain's seeded
-- math.random, -brain-lua-seed) and the player number: the same seed replays
-- the same, and no extra math.random draw happens on this per-tick path.
-- `extra`: an optional extra test fn(mx, my) -> reason or nil, the plug-in
-- point for a predictor of the enemy tank's next shots (not built here).
function M.firefight_spot(state, world, info, now, refuse, emx, emy, skip_mx, skip_my, extra)
  local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  local blocked = state and state.blocked or nil
  local sq = require("squad")
  local blitz_lines = state and sq.blitz_shot_lines(state, world, now, info.player_number)
  local edge = C.MAP_EDGE_BAND
  local tried = 0
  local rej = {}
  local function no(why) rej[why] = (rej[why] or 0) + 1 end
  local cur = state and state._ff_cur
  if not cur or cur.tmx ~= tmx or cur.tmy ~= tmy or cur.emx ~= emx or cur.emy ~= emy then
    local list = M.firefight_spot_order(tmx, tmy, emx, emy)
    local top = math.min(C.BUILDER_FIREFIGHT_SPOT_TOP_EVERY_TICK or #list, #list)
    cur = { tmx = tmx, tmy = tmy, emx = emx, emy = emy, list = list, top = top }
    M.firefight_reshuffle(state, info, cur)
    if state then state._ff_cur = cur end
  end
  local list, top, perm = cur.list, cur.top, cur.perm
  local cap = C.BUILDER_FIREFIGHT_SPOT_MAX_PER_TICK or #list
  rej.from, rej.of, rej.checked = cur.i, #perm, 0
  -- The top squares, then this tick's share of the shuffled sweep.
  local k, i = 0, cur.i
  while rej.checked < cap do
    local c
    if k < top then
      k = k + 1
      c = list[k]
    elseif i <= #perm then
      c = list[perm[i]]
      i = i + 1
    else
      break
    end
    rej.checked = rej.checked + 1
    local cx, cy = c.mx, c.my
    local blk_until = blocked and blocked[cy * C.MAP_W + cx] or nil
    local tt = U.ttype(cx, cy)
    if cx == skip_mx and cy == skip_my then no("refused")
    elseif blk_until and now < blk_until then no("blocked")
    elseif not U.is_placeable(cx, cy, world) then no("not_placeable")
    elseif not (tt == C.T_GRASS or tt == C.T_ROAD or tt == C.T_SWAMP
                or tt == C.T_RUBBLE or tt == C.T_CRATER) then no("terrain")
    elseif cx <= edge or cx >= C.MAP_W - edge or cy <= edge or cy >= C.MAP_W - edge then no("edge")
    elseif bit.band(U.traw(cx, cy), TERRAIN_MINE_FLAG) ~= 0 then no("mine")
    elseif M.place_tile_check(state, world, info, cx, cy, now, true) then no("tile_check")
    elseif PF.wall_hp_between(tmx, tmy, cx, cy) ~= 0 then no("wall_between")
    elseif blitz_lines and sq.tile_on_blitz_line(world, blitz_lines, cx, cy, now) then no("blitz_line")
    elseif lgm_walk_from_tank(info, tmx, tmy, cx, cy) == -1 then no("unreachable")
    elseif extra and extra(cx, cy) then no("extra")
    else
      tried = tried + 1
      -- The pill shot check may leave a tank steer for the square it was
      -- asked about (danger.pill_send_check, state._send_steer). Only the
      -- square we send keeps one: a refused square's steer is undone.
      local steer = state and state._send_steer
      if not refuse("place_pill", cx, cy) then
        if state then state._ff_cur = nil end   -- sent: the cursor resets
        return cx, cy, c.deg, tried, rej
      end
      if state then state._send_steer = steer end
      no("send_check")
      -- The first square the send check refused, and why: the log's
      -- "first=" (the bail record send_refused leaves on the state).
      if not rej.first then
        local nd = state and state._builder_no_dispatch
        local h = state and state._builder_last_hit
        rej.first = string.format("(%d,%d)%s", cx, cy,
          h and string.format(":%s+%dt", tostring(h.how), h.t or -1)
          or (nd and (":" .. tostring(nd.why)) or ""))
      end
    end
  end
  -- Next tick goes on from here; a finished sweep starts a new shuffle.
  cur.i = i
  if i > #perm then M.firefight_reshuffle(state, info, cur) end
  return nil, nil, nil, tried, rej
end

-- A new sweep for the firefight cursor: cur.perm = the indexes after the top
-- squares (cur.top + 1 .. #cur.list) in a fresh Fisher-Yates order, cur.i = 1.
-- The draws come from state._ff_rng, a Park-Miller stream (x * 48271 mod
-- 2^31 - 1; every product is exact in a double) seeded once per bot.
function M.firefight_reshuffle(state, info, cur)
  local perm = {}
  for j = cur.top + 1, #cur.list do perm[#perm + 1] = j end
  local x = state and state._ff_rng
  if not x then
    x = ((state and state.replan_draw or 0) * 7919
         + (info and info.player_number or 0) * 104729) % 2147483646 + 1
  end
  for j = #perm, 2, -1 do
    x = (x * 48271) % 2147483647
    local r = x % j + 1
    perm[j], perm[r] = perm[r], perm[j]
  end
  if state then state._ff_rng = x end
  cur.perm, cur.i = perm, 1
end

-- "why=n ..." of a firefight_spot reject tally, in a fixed order, for the log.
function M.firefight_rej_str(rej)
  if not rej then return "" end
  local keys = {}
  for k in pairs(rej) do
    if k ~= "first" and k ~= "from" and k ~= "of" and k ~= "checked" then keys[#keys + 1] = k end
  end
  table.sort(keys)
  local out = {}
  for _, k in ipairs(keys) do out[#out + 1] = k .. "=" .. rej[k] end
  if rej.first then out[#out + 1] = "first=" .. rej.first end
  if rej.checked then
    out[#out + 1] = string.format("looked=%d from=%d of=%d", rej.checked, rej.from or 0, rej.of or 0)
  end
  return table.concat(out, " ")
end

-- Should the builder be sent from where we stand, rather than the tank driving
-- onto the spot first? Any ONE of three:
--
--   vulnerability <= 30      we stand to lose too much to risk the drive
--   imdanger      <= 30      too much is arriving to risk it
--   coverage_at(target) > 0  the SPOT is inside a hostile pill's reach
--
-- The third is what fixes the original failure, and it is independent of how
-- the bot is doing: bot2 was healthy, and the spot was the problem, not the
-- bot. threat.coverage_at is a plain O(1) count of hostile pills covering a
-- tile. Greater than zero means standing there means being shot at, so don't
-- stand there -- at any armour.
--
-- A healthy bot placing on safe ground still drives up and places precisely,
-- which is cheaper and more accurate. Only a covered or dangerous placement
-- forces the stand-off. Returns the reason, so the log can say which fired.
function M.dispatch_trigger(state, world, px, py)
  if (state.vuln or 100) <= (C.PLACE_DISPATCH_VULN or 30) then return "vuln" end
  if (state.imdanger or 100) <= (C.PLACE_DISPATCH_IMDANGER or 30) then return "imdanger" end
  if (threat.coverage_at(px, py) or 0) > 0 then return "coverage" end
  return nil
end

-- C.PLACE_FEW_CHOICES_DRIVE_CLOSER (Andrew, 2026-12-13; hvm7 g16 bot1
-- t=11147): true when a long send to this strategic placement is held to
-- C.PLACE_FEW_CHOICES_MAX_SEND, because the scan that picked it scored
-- C.PLACE_FEW_CHOICES_N squares or fewer (goal._place_n_cands). Exempt: the
-- "vuln" and "imdanger" triggers (the tank is in trouble), a forced or
-- emergency placement (goal._place_forced) and a focused spike spot (its tank
-- stops at the stand place). The send rule (set_mode) and the world sim's
-- send point (goals.lua wsim_evaluate_goal) both ask this. Knob off: false.
function M.few_choices_hold(goal, trigger)
  if not C.PLACE_FEW_CHOICES_DRIVE_CLOSER or not goal then return false end
  if goal.kind ~= "place_pill_strategic" or goal._place_forced or goal._focus_spike then
    return false
  end
  if trigger == "vuln" or trigger == "imdanger" then return false end
  local n = goal._place_n_cands
  return n ~= nil and n <= (C.PLACE_FEW_CHOICES_N or 10)
end

-- C.PLACE_UNREACH_DRIVE_UP (bug fix 2026-12-05, 20261205_131558 bcb bot1
-- t=19847): the builder cannot walk to a covered drop spot from the tank's
-- square, but the tank is not on the spot yet. The long send fired on the
-- "coverage" trigger from 13-16 tiles out, the man's walk sim hit the river
-- between (man speed 0 on river), and decide() gave up "unreachable" on the
-- first tick -- five good spots blocked in 20 ticks while the tank's own A*
-- to each one succeeded. True here means: do not give up, let the tank keep
-- driving to the spot (the goal's nav already does) and send the man when he
-- can reach. Only the "coverage" trigger: a "vuln" / "imdanger" trigger means
-- the tank itself should not go closer, and keeps the old give-up.
-- Knob off: always false.
function M.place_drive_up(state, world, info, px, py, can_reach)
  if not C.PLACE_UNREACH_DRIVE_UP or can_reach then return false end
  local tmx = bit.rshift(info.tankx, 8)
  local tmy = bit.rshift(info.tanky, 8)
  if U.mdist(tmx, tmy, px, py) <= 1 then return false end
  return M.dispatch_trigger(state, world, px, py) == "coverage"
end

-- C.PLACE_UNREACH_DRIVE_UP: true when the tank is closer (U.rdist) to the
-- drop spot than it has been since this spot was first refused. decide()
-- then restarts the PLACE_REFUSE_GIVEUP_TICKS count, so the "refused"
-- give-up fires only after that many ticks with no progress: a tank that
-- cannot path there, or is parked, still gives up.
function M.place_drive_progress(b, gkey, pdist)
  if b.place_drive_key ~= gkey or pdist < (b.place_drive_best or math.huge) then
    b.place_drive_key, b.place_drive_best = gkey, pdist
    return true
  end
  return false
end

-- Support-pill veto (shared by builder's in-combat guard drop AND goals.lua's
-- offensive build, same pairing as guard_build_spot): a live friendly/allied
-- pill within SUPPORT_PILL_RADIUS already does the guard-pill job — placing
-- another right beside it wastes a carried pill. Only a reasonably healthy pill
-- counts (> SUPPORT_PILL_MIN_HP); a nearly-dead one is about to pop, so the
-- build proceeds as its replacement. Returns the covering pill (or nil).
--
-- emx/emy are OPTIONAL. Passed, the pill must be in range of BOTH us and that
-- enemy to count as support: a pill sitting behind us covers us but cannot
-- shoot the tank we are fighting, and vetoing on it means declining to build
-- reinforcement for a fight nothing of ours can reach.
--
-- Omitted, the test is tank-only — which is what the in-combat guard drop
-- wants. There the trigger has NO distance gate on attack_tank, so the enemy
-- is routinely at detection range, far outside 8 tiles of any pill of ours;
-- requiring the second test would mean the veto almost never fired and the bot
-- dropped guard pills in fights where it already had cover.
function M.nearby_support_pill(world, tmx, tmy, emx, emy)
  local r = C.SUPPORT_PILL_RADIUS or 8
  local r2 = r * r
  local min_hp = C.SUPPORT_PILL_MIN_HP or 4
  for _, p in pairs(world.pills or {}) do
    if (p.owner == "friendly" or p.owner == "allied") and not p.in_tank
       and (p.health or 0) > min_hp then
      local dx, dy = p.mx - tmx, p.my - tmy
      if dx * dx + dy * dy <= r2 then
        if emx == nil then return p end
        local ex, ey = p.mx - emx, p.my - emy
        if ex * ex + ey * ey <= r2 then return p end
      end
    end
  end
  return nil
end

-- Hoisted: was reallocated inside the wall-build threat-blocker
-- inner loop (per pill_threat × per direction = up to ~30 allocs/tick
-- when in build mode). Module-scope constant.
local BAD_TERRAIN_FOR_WALL = {
  [C.T_BUILDING]=true, [C.T_HALFBUILD]=true,
  [C.T_RIVER]=true, [C.T_DEEPSEA]=true,
  [C.T_PILLBOX]=true, [C.T_SWAMP]=true,
}

-- -------------------------------------------------------------------------
-- spare_pill_panic (C.PANIC_BUILD_SPARE_PILL, Andrew 2026-12-05): a carried
-- pill with no job is placed now with the panic build. Called by set_mode
-- after the in-combat guard drop, and uses that same background drop
-- (guard_build_spot -> b.mode "place_pill"): the tank keeps its goal.
-- "No job" = all of:
--   * the goal is an attack_pill take that will not drop pillbox blockers:
--     a blitz soldier (goal._blitz, not _blitz_cmdr), or substate
--     blitz_wait (shield built, or the unshielded charge) or charge;
--   * the portfolio utility target is 0 (PP.targets over all our pills,
--     the number PLACE_HOLD_UTIL holds against).
-- Holds (logged): a focused spike reserve (focus_vote.reserved), our tiles
-- of a passed spike plan (focus_vote.my_tiles), a spike pair second pill
-- (spike.second_pending), builder out / in boat / busy (mode not the take's
-- "suppressed"), trees < PILL_PLACE_TREE_COST, no guard spot, or the spot
-- not allowed by focus_vote.may_place. Threat direction: nearest enemy
-- tank, else the take's pill. b.spare_panic tells set_mode's new-pill net
-- to skip only its "blitz_active" refusal. Print2: SPARE_PILL_PANIC, on
-- change only. Knob off: returns at once, nothing changes.
-- -------------------------------------------------------------------------
function M.spare_pill_panic(state, world, info, goal, b)
  if not C.PANIC_BUILD_SPARE_PILL then return end
  local carry = info.carried_pills or 0
  local why
  if carry >= 1 and goal and goal.kind == "attack_pill" then
    if goal._blitz and not goal._blitz_cmdr then why = "blitz_soldier"
    elseif goal.substate == "blitz_wait" then why = "blitz_wait"
    elseif goal.substate == "charge" then why = "charge" end
  end
  local ut
  if why then
    local total = 0
    for _, p in pairs(world.pills or {}) do
      if p.in_tank then
        if p.owner == "friendly" or p.owner == "allied" then total = total + 1 end
      elseif p.owner == "friendly" and (p.health or 0) > 0 then
        total = total + 1
      end
    end
    -- Our own carried pills, also when world.pills does not list them yet.
    if total < carry then total = carry end
    if C.UTIL_RESERVE_TEAM_VIEW then
      -- Team utility (allies' pills about to go down count as placed) over
      -- the target: the spare is surplus. At or under it: keep it. (The old
      -- test below never let the panic run with PP_UTIL_PER_PILLS on: the
      -- target is at least 1 whenever the team has a pill.)
      local tu = require("place_line").team_counts(world, carry)
      tu, total = require("place_pending").team_util(state, world, info, tu, total, state.tick)
      ut = require("pill_portfolio").targets(total).utility
      if tu <= ut then why = nil end
    else
      ut = require("pill_portfolio").targets(total).utility
      if ut ~= 0 then why = nil end
    end
  end
  if not why then b._spare_key = nil; return end
  local now = state.tick or 0
  local FV = require("focus_vote")
  local hold
  if FV.reserved(state) then hold = "spike_reserve"
  elseif FV.my_tiles(state, info) then hold = "spike_plan"
  elseif require("spike").second_pending(state) then hold = "spike_pair"
  elseif info.man_status ~= C.LGM_INTANK then hold = "builder_out"
  elseif info.inboat then hold = "inboat"
  elseif b.mode ~= "suppressed" then hold = "builder_busy " .. tostring(b.mode)
  elseif (info.trees or 0) < (C.PILL_PLACE_TREE_COST or 4) then
    hold = string.format("trees %d<%d", info.trees or 0, C.PILL_PLACE_TREE_COST or 4)
  end
  local cx, cy
  if not hold then
    local tmx = bit.rshift(info.tankx, 8)
    local tmy = bit.rshift(info.tanky, 8)
    local thx, thy
    local best = math.huge
    for _, et in ipairs((state.perc and state.perc.enemy_tanks) or {}) do
      if et.dist < best then best = et.dist; thx, thy = et.mx, et.my end
    end
    if not thx then
      if goal.mx then thx, thy = goal.mx, goal.my else thx, thy = tmx, tmy - 4 end
    end
    local tier, cands
    -- C.LGM_TRIP_REAL_START: each unreachable candidate costs two walk sims,
    -- and this check runs every tick while it holds. Reuse the verdict for
    -- LGM_TRIP_REAL_START_SPOT_CACHE_TICKS; a new tank square, carry, threat
    -- square or take pill (goal.mx / my) searches again. Knob off: no cache.
    local sc = C.LGM_TRIP_REAL_START and b._spare_spot or nil
    if sc and now >= sc.t and now - sc.t < C.LGM_TRIP_REAL_START_SPOT_CACHE_TICKS
       and sc.tmx == tmx and sc.tmy == tmy and sc.carry == carry
       and sc.thx == thx and sc.thy == thy
       and sc.gmx == goal.mx and sc.gmy == goal.my then
      cx, cy, tier, cands = sc.cx, sc.cy, sc.tier, sc.cands
    else
      cx, cy, tier, cands = M.guard_build_spot(world, info, tmx, tmy, thx, thy, state)
      if C.LGM_TRIP_REAL_START then
        sc = b._spare_spot or {}
        b._spare_spot = sc
        sc.t, sc.tmx, sc.tmy, sc.carry = now, tmx, tmy, carry
        sc.thx, sc.thy, sc.gmx, sc.gmy = thx, thy, goal.mx, goal.my
        sc.cx, sc.cy, sc.tier, sc.cands = cx, cy, tier, cands
      end
    end
    if BRAIN_DEBUG_MODE then state._guard_build_viz = { tick = now, spots = cands, best_cx = cx, best_cy = cy, threat_mx = thx, threat_my = thy, tank_mx = tmx, tank_my = tmy } end
    if not cx then hold = "no_spot"
    elseif not FV.may_place(state, world, cx, cy) then
      hold = "spike_reserve"
      FV.note_reserve(state, info, cx, cy, now, "spare_pill_panic")
    end
  end
  local key = why .. "|" .. (hold and hold:match("^%S+") or "build")
  if b._spare_key ~= key then
    b._spare_key = key
    print2(string.format("SPARE_PILL_PANIC t=%d carry=%d util_target=%s why=%s -> %s",
      now, carry, tostring(ut), why, hold and ("hold (" .. hold .. ")") or "panic build"))
  end
  if hold then return end
  b.mode        = "place_pill"
  b.pill_target = { mx = cx, my = cy }
  b.spare_panic = true
end

-- -------------------------------------------------------------------------
-- Mode mapping: tank goal kind → builder mode
-- -------------------------------------------------------------------------
local GOAL_TO_MODE = {
  flee_to_base   = "opportunistic",  -- danger check in lgm_path_safe handles safety
  rescue_lgm     = "suppressed",
  defend_pill    = "suppressed",
  attack_pill    = "suppressed",     -- overridden to "wall_shield" below when applicable
  -- bpc_pill removed: unified into attack_pill
  pill_place     = "suppressed",     -- overridden to "place_pill" below when dispatching
  attack_tank    = "suppressed",     -- no building during tank combat
  attack_base    = "suppressed",
  repair_pill    = "gather",
  capture_pill   = "gather",
  refuel_at_base = "opportunistic",
  capture_base   = "opportunistic",
  explore              = "infrastructure",
  place_pill_strategic = "place_pill_strategic",
  none                 = "repair_nearby",
  wait_for_lgm         = "suppressed",  -- whole point is to NOT dispatch the LGM
  kill_mine            = "suppressed",  -- de-mine interrupt: LGM stays in (blast!)
}

-- The goal's own builder mode. A land capture_pill (no goal.sea) is
-- "opportunistic" under C.CAPTURE_PILL_BUILDER_FREE, so the builder pool may
-- send the builder on its jobs during the drive; otherwise GOAL_TO_MODE.
local function goal_mode(kind, goal)
  if kind == "capture_pill" and C.CAPTURE_PILL_BUILDER_FREE
     and not (goal and goal.sea) then
    return "opportunistic"
  end
  -- C.BUILDER_FREE_COMBAT_GOALS (2026-11-04): a tank fight or a base attack
  -- does not keep the builder in the tank.
  if C.BUILDER_FREE_COMBAT_GOALS
     and (kind == "attack_tank" or kind == "attack_base") then
    return "opportunistic"
  end
  return GOAL_TO_MODE[kind] or "opportunistic"
end

-- C.BASE_SHIELD_REFUEL_KIND_FIX: with a wall on (wx,wy), does the tank on the
-- base (bmx,bmy) still have a square to drive off onto? One of the other three
-- edge squares must be land or river (not wall, deep sea or a pill).
-- (wx2,wy2): a second planned wall (C.BASE_SHIELD_CLOSE_PILL), or nil.
local BASE_EXIT_TERRAIN = {
  [C.T_ROAD] = true, [C.T_GRASS] = true, [C.T_FOREST] = true,
  [C.T_SWAMP] = true, [C.T_CRATER] = true, [C.T_RUBBLE] = true,
  [C.T_RIVER] = true, [C.T_BOAT] = true, [C.T_REFBASE] = true,
}
function M.base_shield_exit_ok(world, bmx, bmy, wx, wy, wx2, wy2)
  if not bmx or not bmy then return false end
  local PC = require("pill_cover")
  local DX, DY = { 1, -1, 0, 0 }, { 0, 0, 1, -1 }
  for d = 1, 4 do
    local nx, ny = bmx + DX[d], bmy + DY[d]
    if not (nx == wx and ny == wy) and not (nx == wx2 and ny == wy2)
       and U.in_map(nx, ny)
       and BASE_EXIT_TERRAIN[U.ttype(nx, ny)]
       and not PC.pill_on_square(world, nx, ny) then
      return true
    end
  end
  return false
end

-- C.BASE_SHIELD_CLOSE_PILL (2026-12-06): the walls that stop a close pill's
-- shells to a tank on the pad (bmx,bmy). The shell walk is the engine's own
-- (cpf.simulate_shot_with_tanks: start offset, step, and the tank hit circle
-- tested before the square on each step). It runs from the pill to each of
-- the 25 pad points of util.refuel_pad_park's grid. A wall on a square next
-- to the pad stops a shell only when the shell enters that square before it
-- reaches the tank. The plan is the fewest new walls (one, else two) that
-- stop the shell to every point; walls and forest already there count.
-- Returns the new walls ({mx,my} list, build order) or nil. With
-- C.BASE_SHIELD_CLOSE_PARK, when no plan covers every point, it returns the
-- fewest new walls (maybe none) that cover some point, and the park point
-- (M.bsc_park_eval, plus pad, pill, wall mask, tx/ty tiles, wx/wy wu). The squares
-- each shell enters depend only on the pill and the pad, so they are kept
-- on state. BASE_SHIELD_CLOSE_SKIP is logged once per pill and pad when
-- the pad has no plan (open = points still open with the best walls).
local BSC_DX = { 0, 1, 1, 1, 0, -1, -1, -1 }
local BSC_DY = { -1, -1, 0, 1, 1, 1, 0, -1 }
local function bsc_open(masks, w)
  local n = 0
  for k = 1, #masks do
    local m = masks[k]
    if m and bit.band(m, w) == 0 then n = n + 1 end
  end
  return n
end
-- C.BASE_SHIELD_CLOSE_PARK (2026-12-06): the park point for walls w (the
-- bit mask of squares next to the pad). A point is covered when its shell
-- misses or enters a wall square first. The park point is the covered point
-- with the most covered neighbours (of 8) on the 5x5 grid, then the one
-- nearest the grid centre, then the first in scan order. Returns nil when
-- no point is covered, else { i, j (0..4), cov (25-bit mask, bit k-1 for
-- point k = j*5+i+1), ncov (covered count), nb (covered neighbours) }.
function M.bsc_park_eval(masks, w)
  local cov, ncov = 0, 0
  for k = 1, #masks do
    local m = masks[k]
    if m == false or (m and bit.band(m, w) ~= 0) then
      cov = bit.bor(cov, bit.lshift(1, k - 1)); ncov = ncov + 1
    end
  end
  if ncov == 0 then return nil end
  local bi, bj, bnb, bc
  for j = 0, 4 do
    for i = 0, 4 do
      if bit.band(cov, bit.lshift(1, j * 5 + i)) ~= 0 then
        local nb = 0
        for dj = -1, 1 do
          for di = -1, 1 do
            local ni, nj = i + di, j + dj
            if (di ~= 0 or dj ~= 0) and ni >= 0 and ni <= 4 and nj >= 0 and nj <= 4
               and bit.band(cov, bit.lshift(1, nj * 5 + ni)) ~= 0 then
              nb = nb + 1
            end
          end
        end
        local c = (i - 2) * (i - 2) + (j - 2) * (j - 2)
        if not bnb or nb > bnb or (nb == bnb and c < bc) then
          bi, bj, bnb, bc = i, j, nb, c
        end
      end
    end
  end
  return { i = bi, j = bj, cov = cov, ncov = ncov, nb = bnb }
end
-- Is park result p better than q? More covered neighbours, then more covered
-- points. A tie keeps q (the lower wall square, in BSC_DX order).
function M.bsc_park_better(p, q)
  if not p then return false end
  if not q then return true end
  if p.nb ~= q.nb then return p.nb > q.nb end
  return p.ncov > q.ncov
end
-- quiet: no BASE_SHIELD_CLOSE_SKIP line (the C.BASE_SHIELD_PICK_ORDER call
-- for a far pill, which falls back to the side square).
function M.base_shield_close_plan(state, world, pill, bmx, bmy, pdist, quiet)
  if not cpf_simulate_shot_with_tanks then return nil end
  local key = ((pill.my * 256 + pill.mx) * 256 + bmy) * 256 + bmx
  local masks = state._bsc_masks
  -- C.BASE_SHIELD_V2_PLAN: a keyed cache (BSV2_RAY_CACHE_KEYS pads and
  -- pills), not one key that two pills on one pad keep throwing out.
  local mm = C.BASE_SHIELD_V2_PLAN and state._bsc_mask_map
  if mm then masks = mm.map[key] end
  if not masks or masks.key ~= key then
    masks = { key = key }
    local ox, oy = pill.mx * 256 + 128, pill.my * 256 + 128
    local e = C.REFUEL_PARK_EDGE_MARGIN or 0.15
    local step = (1 - 2 * e) / 4
    local tank = { { wx = 0, wy = 0, player_num = 0 } }
    for j = 0, 4 do
      for i = 0, 4 do
        local px = math.floor((bmx + e + step * i) * 256 + 0.5)
        local py = math.floor((bmy + e + step * j) * 256 + 0.5)
        tank[1].wx, tank[1].wy = px, py
        local tiles = cpf.simulate_shot_with_tanks(ox, oy, px, py, cpf.SHOT_PILL, 0, tank, 255)
        local m, hit = 0, false
        for k = 1, #tiles do
          local t = tiles[k]
          if t.hit_type == cpf.SHOT_HIT_TANK then hit = true; break end
          for d = 1, 8 do
            if t.mx == bmx + BSC_DX[d] and t.my == bmy + BSC_DY[d] then
              m = bit.bor(m, bit.lshift(1, d - 1))
            end
          end
        end
        masks[#masks + 1] = hit and m or false   -- false: the shell misses
      end
    end
    state._bsc_masks = masks
    if C.BASE_SHIELD_V2_PLAN then
      mm = state._bsc_mask_map
      if not mm or mm.n >= (C.BSV2_RAY_CACHE_KEYS or 8) then
        mm = { n = 0, map = {} }; state._bsc_mask_map = mm
      end
      mm.map[key] = masks
      mm.n = mm.n + 1
    end
  end
  -- C.BASE_SHIELD_PICK_ORDER: the walls and park point in the v2 order.
  if C.BASE_SHIELD_PICK_ORDER then
    return M.bsc_order_plan(state, world, pill, bmx, bmy, pdist, masks, key, quiet)
  end
  -- have: wall or forest already there; can: a wall can go there.
  local PC = require("pill_cover")
  local have, can = 0, 0
  for d = 1, 8 do
    local sx, sy = bmx + BSC_DX[d], bmy + BSC_DY[d]
    if U.in_map(sx, sy) and not (sx == pill.mx and sy == pill.my) then
      local tt, bd = U.ttype(sx, sy), bit.lshift(1, d - 1)
      if tt == C.T_BUILDING or tt == C.T_HALFBUILD or tt == C.T_FOREST then
        have = bit.bor(have, bd)
      elseif not BAD_TERRAIN_FOR_WALL[tt]
             and not (world.base_at and world.base_at[sy * C.MAP_W + sx])
             and not PC.pill_on_square(world, sx, sy) then
        can = bit.bor(can, bd)
      end
    end
  end
  local best = bsc_open(masks, have)
  if best == 0 then return nil end   -- already shielded
  local d1w, d2w
  for d1 = 1, 8 do
    if bit.band(can, bit.lshift(1, d1 - 1)) ~= 0 then
      local o = bsc_open(masks, bit.bor(have, bit.lshift(1, d1 - 1)))
      if o < best then best = o end
      if o == 0 then d1w = d1; break end
    end
  end
  if not d1w then
    for d1 = 1, 7 do
      for d2 = d1 + 1, 8 do
        local w = bit.bor(bit.lshift(1, d1 - 1), bit.lshift(1, d2 - 1))
        if bit.band(can, w) == w then
          local o = bsc_open(masks, bit.bor(have, w))
          if o < best then best = o end
          if o == 0 then d1w, d2w = d1, d2; break end
        end
      end
      if d2w then break end
    end
  end
  -- C.BASE_SHIELD_CLOSE_PARK: no plan covers every point, so take the
  -- fewest walls (none, one, else two) that cover SOME point, and park there.
  if not d1w and C.BASE_SHIELD_CLOSE_PARK then
    local pk, pw = M.bsc_park_eval(masks, have), have
    if not pk then
      for d1 = 1, 8 do
        local bd = bit.lshift(1, d1 - 1)
        if bit.band(can, bd) ~= 0 then
          local p = M.bsc_park_eval(masks, bit.bor(have, bd))
          if M.bsc_park_better(p, pk) then pk, pw = p, bit.bor(have, bd) end
        end
      end
    end
    if not pk then
      for d1 = 1, 7 do
        for d2 = d1 + 1, 8 do
          local w = bit.bor(bit.lshift(1, d1 - 1), bit.lshift(1, d2 - 1))
          if bit.band(can, w) == w then
            local p = M.bsc_park_eval(masks, bit.bor(have, w))
            if M.bsc_park_better(p, pk) then pk, pw = p, bit.bor(have, w) end
          end
        end
      end
    end
    if pk then
      local walls = {}
      for d = 1, 8 do
        local bd = bit.lshift(1, d - 1)
        if bit.band(pw, bd) ~= 0 and bit.band(have, bd) == 0 then
          walls[#walls + 1] = { mx = bmx + BSC_DX[d], my = bmy + BSC_DY[d] }
        end
      end
      local e = C.REFUEL_PARK_EDGE_MARGIN or 0.15
      local step = (1 - 2 * e) / 4
      pk.bmx, pk.bmy, pk.pmx, pk.pmy, pk.wmask = bmx, bmy, pill.mx, pill.my, pw
      pk.e, pk.step, pk.n = e, step, #masks
      pk.tx, pk.ty = bmx + e + step * pk.i, bmy + e + step * pk.j
      pk.wx = math.floor(pk.tx * 256 + 0.5)
      pk.wy = math.floor(pk.ty * 256 + 0.5)
      return walls, pk
    end
  end
  if not d1w then
    M.bsc_skip_log(state, key, bmx, bmy, pill, pdist, best, #masks)
    return nil
  end
  local walls = { { mx = bmx + BSC_DX[d1w], my = bmy + BSC_DY[d1w] } }
  if d2w then walls[2] = { mx = bmx + BSC_DX[d2w], my = bmy + BSC_DY[d2w] } end
  return walls
end
-- BASE_SHIELD_CLOSE_SKIP, once per pill and pad (open = points still open
-- with the best walls, of n).
function M.bsc_skip_log(state, key, bmx, bmy, pill, pdist, best, n)
  do
    local seen = state._bsc_skip_key == key
    if C.BASE_SHIELD_V2_PLAN then
      local sm = state._bsc_skip_map
      if not sm or sm.n >= (C.BSV2_RAY_CACHE_KEYS or 8) then
        sm = { n = 0, map = {} }; state._bsc_skip_map = sm
      end
      seen = sm.map[key]
      if not seen then sm.map[key] = true; sm.n = sm.n + 1 end
    end
    if not seen then
      state._bsc_skip_key = key
      print2(string.format(
        "BASE_SHIELD_CLOSE_SKIP t=%d pad=(%d,%d) pill=(%d,%d) dist=%d anger=%.2f open=%d/%d (no wall next to the pad stops every shell)",
        state.tick or 0, bmx, bmy, pill.mx, pill.my, pdist or -1, pill.anger or 0,
        best, n))
    end
  end
end

-- C.BASE_SHIELD_PICK_ORDER (2026-12-11): the close plan and the far-pill
-- side wall pick their walls in the base_shield_v2 order. masks and key
-- come from base_shield_close_plan (the shell to each of the 25 pad points).
-- Square classes are base_shield_v2.square_class: a wall or half wall
-- stands (cover now); grass, road and forest can take a new wall (forest
-- is harvested first, so it ranks lower); swamp, water, boats, bases,
-- pills and mines take none.
-- Each wall set (none, one wall, two walls) is ranked by, in order:
--   1. a park point with all 8 grid neighbours covered (a safe spot);
--   2. more covered neighbours of the park point (bsc_park_eval);
--   3. fewer new walls;
--   4. fewer forest wall squares;
--   5. shorter builder walk from the pad centre (base_shield_v2.walk_gt,
--      the engine speeds: road and grass the same, so a side square
--      beats a diagonal one);
--   6. more covered pad points;
--   7. the wall square order (BSC_DX).
-- (1 to 5 are the v2 plan's order: margin, new wall, forest, walk.)
-- Two walls only when no set with fewer walls gives a safe spot, or none
-- covers a point. Every new wall set leaves the tank a way off the pad.
-- Returns walls ({mx,my} list, build order; maybe empty) and the park
-- record (builder.lua's shape), or nil (shielded already, or no plan).
function M.bsc_order_plan(state, world, pill, bmx, bmy, pdist, masks, key, quiet)
  local have, cand, forest = 0, {}, {}
  for d = 1, 8 do
    local sx, sy = bmx + BSC_DX[d], bmy + BSC_DY[d]
    if not (sx == pill.mx and sy == pill.my) then
      local c = BSV2.square_class(world, sx, sy)
      if c == "stand" then
        have = bit.bor(have, bit.lshift(1, d - 1))
      elseif c == "can" or c == "forest" then
        cand[#cand + 1] = d
        forest[d] = c == "forest"
      end
    end
  end
  local open0 = bsc_open(masks, have)
  if open0 == 0 then
    -- Already shielded: "shielded" plus the standing ring square nearest
    -- the pill, so the far-pill rule keeps that wall (sustain) and does not
    -- add the old side square too (ex7_pick_5_5 video, 2026-12-11).
    local bx, by, bd = nil, nil, math.huge
    for d = 1, 8 do
      if bit.band(have, bit.lshift(1, d - 1)) ~= 0 then
        local sx, sy = bmx + BSC_DX[d], bmy + BSC_DY[d]
        local dd = (sx - pill.mx) ^ 2 + (sy - pill.my) ^ 2
        if dd < bd then bx, by, bd = sx, sy, dd end
      end
    end
    return nil, "shielded", bx, by
  end
  local tcx, tcy = bmx + 0.5, bmy + 0.5
  local walk = {}
  local function rank(ds)
    local w, nf, wk = have, 0, 0
    for x = 1, #ds do
      local d = ds[x]
      w = bit.bor(w, bit.lshift(1, d - 1))
      if forest[d] then nf = nf + 1 end
      local t = walk[d]
      if not t then
        t = BSV2.walk_gt(tcx, tcy, bmx + BSC_DX[d], bmy + BSC_DY[d]); walk[d] = t
      end
      wk = wk + t
    end
    local pk = M.bsc_park_eval(masks, w)
    if not pk then return nil end
    return { pk.nb == 8 and 0 or 1, 8 - pk.nb, #ds, nf, wk, #masks - pk.ncov,
             ds[1] or 0, ds[2] or 0 }, pk, w
  end
  local function better(t, u)
    if not u then return true end
    for x = 1, #t do
      if t[x] ~= u[x] then return t[x] < u[x] end
    end
    return false
  end
  local function exit_ok(d1, d2)
    return M.base_shield_exit_ok(world, bmx, bmy, bmx + BSC_DX[d1], bmy + BSC_DY[d1],
      d2 and bmx + BSC_DX[d2], d2 and bmy + BSC_DY[d2])
  end
  local bt, bpk, bw, bds
  local function try(ds)
    local t, pk, w = rank(ds)
    if t and better(t, bt) then bt, bpk, bw, bds = t, pk, w, ds end
  end
  try({})
  for _, d in ipairs(cand) do
    if exit_ok(d) then try({ d }) end
  end
  if not bt or bt[1] ~= 0 then
    local st, spk, sw, sds = bt, bpk, bw, bds
    bt, bpk, bw, bds = nil, nil, nil, nil
    for a = 1, #cand - 1 do
      for c = a + 1, #cand do
        if exit_ok(cand[a], cand[c]) then try({ cand[a], cand[c] }) end
      end
    end
    if st and not (bt and bt[1] == 0) then bt, bpk, bw, bds = st, spk, sw, sds end
  end
  if not bt then
    if not quiet then M.bsc_skip_log(state, key, bmx, bmy, pill, pdist, open0, #masks) end
    return nil
  end
  local walls = {}
  for x = 1, #bds do
    walls[x] = { mx = bmx + BSC_DX[bds[x]], my = bmy + BSC_DY[bds[x]] }
  end
  local pk = bpk
  local e = C.REFUEL_PARK_EDGE_MARGIN or 0.15
  local step = (1 - 2 * e) / 4
  pk.bmx, pk.bmy, pk.pmx, pk.pmy, pk.wmask = bmx, bmy, pill.mx, pill.my, bw
  pk.e, pk.step, pk.n = e, step, #masks
  pk.tx, pk.ty = bmx + e + step * pk.i, bmy + e + step * pk.j
  pk.wx = math.floor(pk.tx * 256 + 0.5)
  pk.wy = math.floor(pk.ty * 256 + 0.5)
  pk.order = true
  return walls, pk
end

-- C.BASE_SHIELD_ANY_GOAL (2026-12-06): the base shield for a tank that sits
-- on a friendly base pad under flee_to_base or refuel_at_base. goals.lua arms
-- the shield only at a replan, only for refuel_at_base, and only when that
-- goal's own base is the tank square. Debug session
-- 20261206_014555_1_shakedown_bcb bot0: from tick 18300 to 19181 the tank sat
-- on base #15 (116,141) under pill #1 (117,135), armour 10 -> 0, with 16-22
-- trees. The goal was flee_to_base #15 or refuel_at_base #14 (another base),
-- so no wall went up until refuel_at_base #15 won at 19181. This runs each
-- tick from set_mode. The pill rules are the goals.lua "Base shield" rules
-- (keep them the same): a pill BASE_SHIELD_MIN_DIST+ away, calm (anger below
-- BASE_SHIELD_MAX_ANGER) or firing (anger above 0.3) from 4+ tiles. The wall
-- goes on the pad side that faces the pill. Returns pill, dist, wx, wy.
-- C.BASE_SHIELD_CLOSE_PILL: a pill those rules turn down (closer than
-- BASE_SHIELD_MIN_DIST, or firing from 3) is taken when
-- base_shield_close_plan finds walls that stop its shells to the pad. Then
-- wx, wy is the first wall to build and a 5th value lists all of them.
-- C.BASE_SHIELD_CLOSE_PARK: a 6th value is the park point when the walls
-- cover only part of the pad (the list can then be empty: walls all up,
-- and wx, wy are nil).
-- C.BASE_SHIELD_V2_PLAN pick, shared by base_shield_pick (the arm, on the
-- pad) and goals.lua M.refuel_shield_price (C.REFUEL_SHIELDED_PRICE, the
-- refuel price before the trip), so price and arm never disagree.
-- threats: perception-shaped { pill, dist } rows (perc.pill_threats on the
-- pad; M.bsv2_pad_threats for a pad we are not on). The nearest pill with
-- a plan that some shell reaches wins. Returns pill, dist, walls, pk, or
-- nil, nil, nil, nil, none (none: the first pill with no plan at all).
function M.bsv2_pick(state, world, threats, bmx, bmy)
  local others = {}
  for _, pt in ipairs(threats) do others[#others + 1] = pt.pill end
  local order = {}
  for _, pt in ipairs(threats) do order[#order + 1] = pt end
  table.sort(order, function(a, c)
    if a.dist ~= c.dist then return a.dist < c.dist end
    return (a.pill.my * 256 + a.pill.mx) < (c.pill.my * 256 + c.pill.mx)
  end)
  local none
  for _, pt in ipairs(order) do
    local w, pk = BSV2.plan(state, world, pt.pill, bmx, bmy, others)
    if w and not pk.free then return pt.pill, pt.dist, w, pk end
    if not w and not none then none = pt end
  end
  return nil, nil, nil, nil, none
end

-- The perc.pill_threats rows (perception.lua) a tank parked on pad
-- (bmx,bmy) would see: live hostile/neutral pills within PILL_RANGE_MAP,
-- the same distance rule (C.PILL_THREATS_EUCLID).
function M.bsv2_pad_threats(world, bmx, bmy)
  local out = {}
  for id, p in pairs(world and world.pills or {}) do
    if p.owner ~= "friendly" and p.owner ~= "allied" and (p.health or 0) > 0 then
      local d = C.PILL_THREATS_EUCLID and U.edist(bmx, bmy, p.mx, p.my)
                or U.mdist(bmx, bmy, p.mx, p.my)
      if d <= C.PILL_RANGE_MAP then
        out[#out + 1] = { pill = p, id = id, dist = d, anger = p.anger or 0 }
      end
    end
  end
  return out
end

function M.base_shield_pick(state, tmx, tmy, world)
  local shield_pill, shield_dist, walls, park = nil, math.huge, nil, nil
  local pill_threats = state.perc and state.perc.pill_threats or {}
  -- C.BASE_SHIELD_V2_PLAN (2026-12-06): base_shield_v2.plan for every pill,
  -- at any distance and anger (the old far-pill rule left 52 of the 25-point
  -- grids' points open over the test offsets; a pill at anger 0.30 exactly
  -- got no shield; two-wall plans never ran). The nearest pill with a plan
  -- wins. A pill whose grid is all out of range or blocked needs nothing
  -- and is passed over. No plan for any pill: the old rules below.
  if C.BASE_SHIELD_V2_PLAN and world and BSV2.exact_sim() then
    local pill, dist, w, pk, none = M.bsv2_pick(state, world, pill_threats, tmx, tmy)
    if pill then
      local w1 = w[1]
      return pill, dist, w1 and w1.mx, w1 and w1.my, w, pk
    end
    if not none then return nil end   -- every pill: no shell reaches the pad
    BSV2.skip_log(state, tmx, tmy, none)
  end
  local close = C.BASE_SHIELD_CLOSE_PILL and world
  -- C.BASE_SHIELD_PICK_ORDER: the far-pill rule takes the walls and park
  -- point of base_shield_close_plan (bsc_order_plan order) too; no plan
  -- (shielded already, or no wall covers a point), or no engine-exact shell
  -- walk (base_shield_v2.exact_sim): the side square below.
  local order = C.BASE_SHIELD_PICK_ORDER and world and BSV2.exact_sim()
  local shielded
  for _, pt in ipairs(pill_threats) do
    if pt.dist >= C.BASE_SHIELD_MIN_DIST and pt.dist < shield_dist then
      if pt.anger < C.BASE_SHIELD_MAX_ANGER
         or (pt.anger > 0.3 and pt.dist >= 4) then
        shield_pill, shield_dist, walls, park = pt.pill, pt.dist, nil, nil
        shielded = nil
        if order then
          local w, pk, sx, sy = M.base_shield_close_plan(state, world, pt.pill, tmx, tmy, pt.dist, true)
          if w then walls, park = w, pk
          elseif pk == "shielded" then shielded = { mx = sx, my = sy } end
        end
      elseif close and pt.anger > 0.3 then
        local w, pk = M.base_shield_close_plan(state, world, pt.pill, tmx, tmy, pt.dist)
        if w then shield_pill, shield_dist, walls, park = pt.pill, pt.dist, w, pk end
      end
    elseif close and pt.dist < shield_dist then
      local w, pk = M.base_shield_close_plan(state, world, pt.pill, tmx, tmy, pt.dist)
      if w then shield_pill, shield_dist, walls, park = pt.pill, pt.dist, w, pk end
    end
  end
  if not shield_pill then return nil end
  if shielded and not walls then
    -- Standing walls already cover the pad: no new wall; name one standing
    -- wall so the sustain loop keeps it.
    return nil, nil, nil, nil, nil, nil,
      (C.BASE_SHIELD_SUSTAIN and shielded.mx)
        and { pill = shield_pill, mx = shielded.mx, my = shielded.my } or nil
  end
  if walls then
    local w1 = walls[1]
    return shield_pill, shield_dist, w1 and w1.mx, w1 and w1.my, walls, park
  end
  local dx, dy = shield_pill.mx - tmx, shield_pill.my - tmy
  local wx, wy
  if math.abs(dx) >= math.abs(dy) then
    wx = tmx + (dx > 0 and 1 or -1); wy = tmy
  else
    wx = tmx; wy = tmy + (dy > 0 and 1 or -1)
  end
  local wtt = U.ttype(wx, wy)
  if wtt == C.T_BUILDING or wtt == C.T_HALFBUILD then
    -- C.BASE_SHIELD_SUSTAIN: no new wall, but the 7th value names the
    -- standing one, so the sustain loop keeps it (repairs it, rebuilds it).
    return nil, nil, nil, nil, nil, nil,
      C.BASE_SHIELD_SUSTAIN and { pill = shield_pill, mx = wx, my = wy } or nil
  end
  if wtt == C.T_RIVER or wtt == C.T_DEEPSEA then return nil end
  -- C.REFUEL_REJECT_UNSHIELDABLE: no wall on a square that holds a pill
  -- (any owner), a base or a boat (engine lgm.c LGM_BUILDING_REQUEST); the
  -- old test let this side square be one (Andrew 2026-12-11: "an enemy
  -- pillbox or enemy base is unpassable").
  if C.REFUEL_REJECT_UNSHIELDABLE
     and require("goals").refuel_shield_square(world, wx, wy) == nil then
    return nil
  end
  return shield_pill, shield_dist, wx, wy
end

-- Arm b.mode = "base_shield" for C.BASE_SHIELD_ANY_GOAL. The pad is the tank
-- square: a friendly base, the goal's base for flee_to_base, any friendly
-- base for refuel_at_base. Sets goal.shield_wall_mx/my (goal._bsa marks them
-- as ours) so decide()'s angry-pill test skips the pill we shield against, as
-- it does for the goals.lua shield; clears them when the tank leaves the pad.
-- C.BASE_SHIELD_CLOSE_PARK: goal._bsc_park is the close plan's park point
-- (set each tick while the plan is live; steering.lua refuel_park_target
-- drives there). It needs no trees once the walls are up.
local function base_shield_any_goal(state, world, info, goal, b)
  local kind = goal.kind
  if goal._bsa then
    goal._bsa = nil
    goal.shield_wall_mx, goal.shield_wall_my = nil, nil
  end
  goal._bsc_park = nil
  if kind ~= "flee_to_base" and kind ~= "refuel_at_base" then
    state._bsv2_park, state._bsv2_protect = nil, nil
    return
  end
  if b.mode == "base_shield" then
    -- C.BASE_SHIELD_V2_PLAN: the park point stays live while the builder
    -- is out (the trees read 0 after dispatch, and the park was dropped).
    local vp = C.BASE_SHIELD_V2_PLAN and state._bsv2_park
    if vp and info.tankx and bit.rshift(info.tankx, 8) == vp.bmx
       and bit.rshift(info.tanky, 8) == vp.bmy then
      goal._bsc_park = vp
    end
    return
  end
  if C.BASE_SHIELD_V2_PLAN then state._bsv2_park, state._bsv2_protect = nil, nil end
  local park_on = C.BASE_SHIELD_CLOSE_PARK and C.BASE_SHIELD_CLOSE_PILL
  -- C.BASE_SHIELD_SUSTAIN: the plan is read with trees short too (the
  -- builder harvests for it; M.base_shield_sustain).
  if not park_on and not C.BASE_SHIELD_SUSTAIN
     and (info.trees or 0) < C.BASE_SHIELD_BUILD_COST then return end
  if not (info.tankx and info.tanky) then return end
  local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  if kind == "flee_to_base" and not (goal.mx == tmx and goal.my == tmy) then return end
  local be = world.base_at and world.base_at[tmy * C.MAP_W + tmx]
  if not (be and be.base and be.base.owner == "friendly") then return end
  local pill, pdist, wx, wy, walls, park, up = M.base_shield_pick(state, tmx, tmy, world)
  if not pill then
    -- C.BASE_SHIELD_SUSTAIN: the one-wall shield already stands.
    if up then b._bs_pick = { pill = up.pill, wx = up.mx, wy = up.my } end
    return
  end
  if C.BASE_SHIELD_SUSTAIN then
    b._bs_pick = { pill = pill, walls = walls, wx = wx, wy = wy, park = park }
  end
  if park and park.v2 then
    -- C.BASE_SHIELD_V2_PLAN: park now, with the trees short too; keep the
    -- park through the dispatch; no harvest may cut the cover forest.
    state._bsv2_park = park
    BSV2.protect(state, park)
    goal._bsc_park = park
    M.bsc_park_log(state, park)
    -- A forest wall square is harvested first (the sustain loop's "clear"
    -- order), so no dispatch from here. C.BSV2_WATER_WALL: a river wall
    -- square gets its road first (the sustain loop's "road" order).
    if #walls == 0 or park.forest or park.river then return end
  end
  if park and #walls == 0 then
    -- C.BASE_SHIELD_CLOSE_PARK: the walls are up; only the park point.
    goal._bsc_park = park
    M.bsc_park_log(state, park)
    return
  end
  -- C.BASE_SHIELD_CLOSE_PILL: the trees for every planned wall (one for the
  -- old rules), and a way off the pad with all of them up.
  if (info.trees or 0) < C.BASE_SHIELD_BUILD_COST * (walls and #walls or 1) then
    -- C.BASE_SHIELD_SUSTAIN: the tank parks for the plan while the builder
    -- harvests the trees for it (only with a forest he may harvest).
    if C.BASE_SHIELD_SUSTAIN and park and #M.bss_forests(tmx, tmy) > 0 then
      goal._bsc_park = park
      M.bsc_park_log(state, park)
    end
    return
  end
  local w2 = walls and walls[2]
  if not M.base_shield_exit_ok(world, tmx, tmy, wx, wy, w2 and w2.mx, w2 and w2.my) then return end
  b.mode = "base_shield"
  b.wall_target = { mx = wx, my = wy }
  b.close_shield = walls and true or nil
  goal.shield_wall_mx, goal.shield_wall_my = wx, wy
  goal._bsa = true
  if park then
    goal._bsc_park = park
    M.bsc_park_log(state, park)
  end
  if walls then
    local ck = string.format("%d,%d|%d,%d|%d,%d", tmx, tmy, pill.mx, pill.my, wx, wy)
    if state._bsc_last ~= ck then
      state._bsc_last = ck
      print2(string.format(
        "BASE_SHIELD_CLOSE t=%d pad=(%d,%d) pill=(%d,%d) dist=%d anger=%.2f walls=%s trees=%d",
        state.tick or 0, tmx, tmy, pill.mx, pill.my, pdist, pill.anger or 0,
        string.format("(%d,%d)", wx, wy)
          .. (w2 and string.format("+(%d,%d)", w2.mx, w2.my) or ""),
        info.trees or 0))
    end
  end
  local key = string.format("%s|%d,%d|%d,%d", kind, tmx, tmy, wx, wy)
  if state._bsa_last ~= key then
    state._bsa_last = key
    print2(string.format(
      "BASE_SHIELD_ANY_GOAL t=%d goal=%s#%s goal_base=(%d,%d) pad=(%d,%d) base#%s wall=(%d,%d) pill=(%d,%d) dist=%.1f anger=%.2f trees=%d",
      state.tick or 0, kind, tostring(goal.target_id), goal.mx or -1, goal.my or -1,
      tmx, tmy, tostring(be.id), wx, wy, pill.mx, pill.my, pdist, pill.anger or 0,
      info.trees or 0))
  end
end

-- BASE_SHIELD_CLOSE_PARK log, once per pad, pill, walls and park point.
-- walls = every wall square the cover counts (built or planned).
function M.bsc_park_log(state, pk)
  local ws = {}
  for d = 1, 8 do
    if bit.band(pk.wmask, bit.lshift(1, d - 1)) ~= 0 then
      ws[#ws + 1] = string.format("(%d,%d)", pk.bmx + BSC_DX[d], pk.bmy + BSC_DY[d])
    end
  end
  if pk.wsq then
    for _, w in ipairs(pk.wsq) do ws[#ws + 1] = string.format("(%d,%d)", w.mx, w.my) end
  end
  local s = string.format("pad=(%d,%d) pill=(%d,%d) walls=%s park=(%.3f,%.3f) grid=(%d,%d)",
    pk.bmx, pk.bmy, pk.pmx, pk.pmy, table.concat(ws, "+"), pk.tx, pk.ty, pk.i, pk.j)
  if state._bsc_park_last == s then return end
  state._bsc_park_last = s
  -- C.BSV2_PARK_BODY_FIT: fit=yes/no, the tank's body fits at the park point.
  print2(string.format("BASE_SHIELD_CLOSE_PARK t=%d %s covered=%d/%d nbrs=%d%s",
    state.tick or 0, s, pk.ncov, pk.n, pk.nb,
    pk.fit == nil and "" or (pk.fit and " fit=yes" or " fit=no")))
end

-- C.BASE_SHIELD_SUSTAIN (2026-12-06, debug session
-- 20261206_014555_1_shakedown_bcb): one BASE_SHIELD_SUSTAIN line. A "hold"
-- or "give_up" line prints once until the reason changes (S._last). once:
-- true (the key is the line's text) or the key string.
function M.bss_log(state, what, detail, once)
  local S = state._bss
  local s = string.format("BASE_SHIELD_SUSTAIN t=%d %s pad=(%d,%d) %s",
    state.tick or 0, what, S and S.bmx or -1, S and S.bmy or -1, detail or "")
  if once and S then
    local k = (once == true) and (what .. " " .. (detail or "")) or once
    if S._last == k then return end
    S._last = k
  elseif S then
    S._last = nil
  end
  print2(s)
end

-- C.BASE_SHIELD_SUSTAIN: keep the base shield up while the tank refuels (or
-- fled) on a friendly pad. Called by set_mode after base_shield_any_goal.
-- state._bss = { bmx, bmy (the pad), walls (the planned wall squares, in
-- plan order), set, pill (the shield pill), farm (a harvest trip out) }.
-- The walls are every wall the plans gave on this pad while the tank sat
-- on it: base_shield_any_goal's pick (b._bs_pick: the close plan's new
-- walls, or every wall square its park cover counts, or the old rules'
-- single wall), or the goals.lua refuel wall. It ends when the tank leaves
-- the pad, the goal is not refuel_at_base / flee_to_base, or the pill is
-- no longer a pill threat. Work, first wall in plan order: a half wall is
-- repaired (BASE_SHIELD_REPAIR_COST), a wall square with no wall is built
-- again (BASE_SHIELD_BUILD_COST). The reserve is BASE_SHIELD_BUILD_COST per
-- planned wall: under it (or under the work's cost) the builder harvests.
-- Sets b.mode = "base_shield", b.bss = { act = "build"|"farm", kind, cost,
-- need } and b.wall_target (the work wall) when there is something to do;
-- decide() hands that to M.base_shield_sustain_decide. b.need_trees is the
-- reserve, so the builder pool keeps those trees.
-- Choice: the trees to keep for the shield (S = state._bss). Today: one
-- full rebuild of every planned wall.
function M.bss_reserve(S)
  return C.BASE_SHIELD_BUILD_COST * #S.walls
end
-- Choice: the wall to work on, in plan order: the first that is half
-- (repair, BASE_SHIELD_REPAIR_COST) or has no wall and can take one
-- (rebuild if it stood before, else build; BASE_SHIELD_BUILD_COST). Marks
-- S.built for squares seen standing. Returns wall, cost, kind or nil.
function M.bss_work(world, S)
  local PC = require("pill_cover")
  local work, wcost, wkind
  for _, w in ipairs(S.walls) do
    local tt, k = U.ttype(w.mx, w.my), w.my * 256 + w.mx
    if tt == C.T_BUILDING then
      S.built[k] = true
    elseif tt == C.T_HALFBUILD then
      S.built[k] = true
      if not work then work, wcost, wkind = w, C.BASE_SHIELD_REPAIR_COST, "repair" end
    elseif not work and tt ~= C.T_FOREST and not BAD_TERRAIN_FOR_WALL[tt]
           and not (world.base_at and world.base_at[w.my * C.MAP_W + w.mx])
           and not PC.pill_on_square(world, w.mx, w.my) then
      work, wcost, wkind = w, C.BASE_SHIELD_BUILD_COST, S.built[k] and "rebuild" or "build"
    end
  end
  return work, wcost, wkind
end

-- C.BASE_SHIELD_V2_SCHED (2026-12-06): the sustain loop's builder
-- schedule. The work, first in plan order: a forest wall square is cleared
-- (a FARM order on it, then built); a wall square with no wall is built or
-- rebuilt; a half wall is repaired after hit BSV2.repair_at_hits(I) or when its
-- count is unknown. (No depth wall: the one wall is next to the pad, so no
-- square lies between it and the tank.) Every send waits for
-- base_shield_v2.gate (the shell gap). A hold keeps
-- b.mode = "base_shield" so no other builder job takes the man; that is the
-- recall (no player-brain recall exists, builder_keepout.lua:33). Recall
-- triggers hold every send: an enemy tank in keep-out
-- (the send's refuse), interval below BSV2.repair_min_iv (gate), the tank
-- knocked off its park point.
-- Trees: reserve BSV2_TREE_RESERVE; under BSV2_TREE_TARGET the builder
-- harvests in the gap between wall jobs, BSV2_FARM_TRIPS trips a gap, when
-- the trip ends before the next repair walk (base_shield_v2.farm_ok); the
-- repair goes first.
function M.bsv2_work(state, world, S, I)
  for _, w in ipairs(S.walls) do
    local tt, k = U.ttype(w.mx, w.my), w.my * 256 + w.mx
    if tt == C.T_BUILDING or tt == C.T_HALFBUILD then S.built[k] = true end
    if tt == C.T_HALFBUILD then
      if BSV2.needs_repair(state, w.mx, w.my, I) then return w, C.BASE_SHIELD_REPAIR_COST, "repair" end
    elseif tt == C.T_FOREST then
      -- only the v2 plan puts a forest square in the walls (its new wall)
      return w, 0, "clear"
    elseif tt == C.T_RIVER and BSV2.square_class(world, w.mx, w.my) == "river" then
      -- C.BSV2_WATER_WALL: the road first (a wall order on a river builds
      -- a boat); the square is then road and takes the wall.
      return w, C.ROAD_BUILD_TERRAIN[C.T_RIVER], "road"
    elseif tt ~= C.T_BUILDING and BSV2.square_class(world, w.mx, w.my) == "can" then
      return w, C.BASE_SHIELD_BUILD_COST, S.built[k] and "rebuild" or "build"
    end
  end
  return nil
end

function M.bsv2_sustain(state, world, info, b, S, now, x)
  local v = S.v2 or {}
  S.v2 = v
  local reserve = C.BSV2_TREE_RESERVE
  b.need_trees = math.max(b.need_trees or 0, reserve)
  local function hold(why)
    M.bss_log(state, "hold", why, true)
    b.mode = "base_shield"
    b.wall_target = nil
    b.bss = { act = "hold", why = why, need = reserve }
  end
  if info.man_status == C.LGM_DEAD then
    M.bss_log(state, "give_up", "why=builder_dead", true)
    S.farm = nil
    return
  end
  -- the man came home: a work trip ends (farm_ok's "right after")
  if info.man_status == C.LGM_INTANK then
    if v.out_kind then
      if v.out_kind ~= "farm" then v.work_back = now; v.gap_farms = 0 end
      v.out_kind = nil
    end
    if S.farm then
      M.bss_log(state, "farm_return", string.format("forest=(%d,%d) trees=%d->%d",
        S.farm.mx, S.farm.my, S.farm.trees, info.trees or 0))
      S.farm = nil
    end
  end
  local work, wcost, wkind = M.bsv2_work(state, world, S, BSV2.interval(state, S, x, now))
  local trees = info.trees or 0
  -- knocked off the park point: hold until the tank parks again. A shell
  -- hit shoves the tank about 120 wu; within one square of the park point
  -- the loop goes on (steering drives back to the point) so the send that
  -- times off that very landing is not lost. Further off: hold.
  local pk = S.park
  if pk and info.tankx then
    local dx, dy = info.tankx - pk.wx, info.tanky - pk.wy
    local r = 256
    if dx * dx + dy * dy > r * r then
      if work or trees < reserve then hold("off_park") end
      return
    end
  end
  local act
  if work and trees >= wcost then
    act = "build"
    if wkind == "build" then
      local o2
      for _, w in ipairs(S.walls) do
        local tt = U.ttype(w.mx, w.my)
        if w ~= work and not o2 and tt ~= C.T_BUILDING and tt ~= C.T_HALFBUILD then o2 = w end
      end
      if not M.base_shield_exit_ok(world, S.bmx, S.bmy, work.mx, work.my, o2 and o2.mx, o2 and o2.my) then
        return hold(string.format("why=no_exit wall=(%d,%d)", work.mx, work.my))
      end
    end
    local ok, why = BSV2.gate(state, world, info, S, work, wkind, now, x)
    if not ok then
      return hold(string.format("%s wall=(%d,%d) why=gate %s", wkind, work.mx, work.my, why or ""))
    end
  elseif trees < math.max(reserve, wcost or 0) then
    if #M.bss_forests(S.bmx, S.bmy) > 0 then
      act = "farm"
    else
      M.bss_log(state, "give_up", string.format("why=no_forest trees=%d need=%d", trees, reserve), true)
      M.bss_no_forest_reject(state, S)
      return
    end
  elseif trees < C.BSV2_TREE_TARGET and #M.bss_forests(S.bmx, S.bmy) > 0 then
    act = "farm"   -- a gap harvest (farm_ok times it against the next repair)
  end
  if not act then return end
  b.mode = "base_shield"
  b.wall_target = (act == "build") and { mx = work.mx, my = work.my } or nil
  b.bss = { act = act, kind = wkind, cost = wcost,
            need = act == "farm" and C.BSV2_TREE_TARGET or reserve, v2 = true }
end

-- C.BSV2_NO_REACH_LIMIT (2026-12-11, Andrew: "2s seems good"): called once
-- a think from M.base_shield_sustain, before decide(). decide() sets
-- S.nr_since (the first think the wall job was held why=no_reach) and
-- S.nr_wall (that wall square's key), and clears them when the wall passes
-- the reach check (the job goes out, or is held refused / shell_due). The
-- holds between (why=gate: the v2 schedule waits for the shell gap, so
-- decide() sees the job only a tick or two each pill interval; off_park)
-- keep the count: the job cannot go out. The wall square built (a wall
-- stands) resets it; the tank off the base ends S, so it resets too.
-- Returns the brain ticks since the first no_reach hold when that reaches
-- BSV2_NO_REACH_WAIT_GT, else nil.
function M.bsv2_no_reach_limit(S, now)
  if not S.nr_since then return nil end
  local k = S.nr_wall
  if k and U.ttype(k % 256, math.floor(k / 256)) == C.T_BUILDING then
    S.nr_since, S.nr_wall, S.nr_left = nil, nil, nil
    return nil
  end
  local waited = now - S.nr_since
  if waited < C.BSV2_NO_REACH_WAIT_GT then return nil end
  return waited
end

function M.base_shield_sustain(state, world, info, goal, b)
  local S = state._bss
  local kind = goal.kind
  local tmx = info.tankx and bit.rshift(info.tankx, 8)
  local tmy = info.tanky and bit.rshift(info.tanky, 8)
  local be = tmx and tmy and world.base_at and world.base_at[tmy * C.MAP_W + tmx]
  local why
  -- C.BASE_SHIELD_V2_SCHED: a shell hit shoved the tank off the pad tile,
  -- but it is still within one square of the loop's pad and the goal is
  -- still the refuel: keep the loop (steering drives back to the park point).
  local shoved = false
  if C.BASE_SHIELD_V2_SCHED and S and tmx and (kind == "refuel_at_base" or kind == "flee_to_base")
     and (tmx ~= S.bmx or tmy ~= S.bmy)
     and math.abs(tmx - S.bmx) <= 1 and math.abs(tmy - S.bmy) <= 1 then
    local sb = world.base_at and world.base_at[S.bmy * C.MAP_W + S.bmx]
    shoved = (sb and sb.base and sb.base.owner == "friendly") and true or false
  end
  if shoved then
    -- no end; the pad is the loop's pad
  elseif kind ~= "refuel_at_base" and kind ~= "flee_to_base" then why = "goal=" .. tostring(kind)
  elseif not (be and be.base and be.base.owner == "friendly") then why = "off_pad"
  elseif kind == "flee_to_base" and not (goal.mx == tmx and goal.my == tmy) then why = "off_pad"
  elseif S and (S.bmx ~= tmx or S.bmy ~= tmy) then why = "new_pad" end
  if why then
    if S then
      M.bss_log(state, "end", "why=" .. why)
      state._bss = nil
      S = nil
    end
    if why ~= "new_pad" then return end
  end
  -- The plan this tick (none while shoved: the pick is for the pad tile).
  local pk, pw = b._bs_pick, nil
  if shoved then pk = nil end
  if pk and pk.park and pk.park.v2 then
    -- C.BASE_SHIELD_V2_PLAN: every wall square the park cover counts
    -- (standing, forest to clear, or the new wall).
    pw = {}
    for _, w in ipairs(pk.park.wsq or {}) do pw[#pw + 1] = { mx = w.mx, my = w.my } end
  elseif pk and pk.park then
    pw = {}
    for d = 1, 8 do
      if bit.band(pk.park.wmask, bit.lshift(1, d - 1)) ~= 0 then
        local sx, sy = tmx + BSC_DX[d], tmy + BSC_DY[d]
        if U.ttype(sx, sy) ~= C.T_FOREST then pw[#pw + 1] = { mx = sx, my = sy } end
      end
    end
  elseif pk and pk.walls then
    pw = {}
    for _, w in ipairs(pk.walls) do pw[#pw + 1] = { mx = w.mx, my = w.my } end
  elseif pk and pk.wx then
    pw = { { mx = pk.wx, my = pk.wy } }
  elseif b.mode == "base_shield" and b.wall_target then
    pw = { { mx = b.wall_target.mx, my = b.wall_target.my } }
  end
  if pw and #pw > 0 then
    if not S then
      S = { bmx = tmx, bmy = tmy, walls = {}, set = {}, built = {} }
      state._bss = S
    end
    local added = {}
    for _, w in ipairs(pw) do
      local k = w.my * 256 + w.mx
      if not S.set[k] then
        S.set[k] = true
        S.walls[#S.walls + 1] = w
        added[#added + 1] = string.format("(%d,%d)", w.mx, w.my)
      end
    end
    if pk and pk.pill then S.pill = { mx = pk.pill.mx, my = pk.pill.my } end
    if pk and pk.park and pk.park.v2 then S.park = pk.park end
    if #added > 0 then
      M.bss_log(state, "plan", string.format("pill=(%d,%d) walls+=%s now=%d trees=%d",
        S.pill and S.pill.mx or -1, S.pill and S.pill.my or -1,
        table.concat(added, "+"), #S.walls, info.trees or 0))
    end
  end
  if not S then return end
  -- No plan this tick and no planned wall ever seen standing: the shield
  -- rules no longer ask for it (nothing to keep up).
  if not shoved and not (pw and #pw > 0) and next(S.built) == nil then
    local any = false
    for _, w in ipairs(S.walls) do
      local tt = U.ttype(w.mx, w.my)
      if tt == C.T_BUILDING or tt == C.T_HALFBUILD then any = true; break end
    end
    if not any then
      M.bss_log(state, "end", "why=no_plan")
      state._bss = nil
      return
    end
  end
  -- The shield pill is gone (dead, ours, or out of range): done.
  -- C.BASE_SHIELD_PILL_AT_PAD (2026-12-10, debug session
  -- 20261209_235434_3_helm100c_g016 bot0 15.5-15.8 min, base #10): judge
  -- the pill from the world pill table and its range to the PAD (the
  -- PILL_RANGE_MAP test the pick used, from the pad), not the tank-range
  -- perception list. Each pill hit pushed the tank 1 tile west off the
  -- pad; at 10 steps from the tank the pill left pill_threats and the
  -- shield ended pill_gone and restarted on every hit.
  -- C.PILL_THREATS_EUCLID: the pad range is straight-line, as the pick's.
  if S.pill and C.BASE_SHIELD_PILL_AT_PAD then
    local live = false
    for _, p in pairs(world and world.pills or {}) do
      if p.mx == S.pill.mx and p.my == S.pill.my then
        live = (p.health or 0) > 0 and not p.in_tank
               and (p.owner == "hostile" or p.owner == "neutral")
               and (C.PILL_THREATS_EUCLID and U.edist(S.bmx, S.bmy, p.mx, p.my)
                    or U.mdist(S.bmx, S.bmy, p.mx, p.my)) <= C.PILL_RANGE_MAP
        break
      end
    end
    if not live then
      M.bss_log(state, "end", string.format("why=pill_gone pill=(%d,%d) (BASE_SHIELD_PILL_AT_PAD)",
        S.pill.mx, S.pill.my))
      state._bss = nil
      return
    end
  elseif S.pill then
    local live = false
    for _, pt in ipairs(state.perc and state.perc.pill_threats or {}) do
      if pt.pill.mx == S.pill.mx and pt.pill.my == S.pill.my then live = true; break end
    end
    if not live then
      M.bss_log(state, "end", string.format("why=pill_gone pill=(%d,%d)", S.pill.mx, S.pill.my))
      state._bss = nil
      return
    end
  end
  local now = state.tick or 0
  local x2 = (C.BASE_SHIELD_V2_SCHED or C.BASE_SHIELD_V2_STAY)
             and require("live_physics").context(info, {}) or nil
  -- C.BSV2_NO_REACH_LIMIT: the wall job held no_reach too long: give up
  -- on the wall, leave the base, block it as unusable.
  if C.BSV2_NO_REACH_LIMIT then
    local waited = M.bsv2_no_reach_limit(S, now)
    if waited and not S.nr_left then
      S.nr_left = true
      local key = U.mkey(S.bmx, S.bmy)
      local until_t = now + require("refuel_fire_fallback").abort_block_ticks()
      if not (state.blocked and (state.blocked[key] or 0) >= until_t) then
        U.set_blocked(state, key, until_t, "bsv2_no_reach_limit")
      end
      BSV2.leave(state, S.bmx, S.bmy, "no_reach_limit", now, S, info,
        x2 or require("live_physics").context(info, {}))
      M.bss_log(state, "leave", string.format("why=no_reach_limit waited=%d", waited), true)
    end
  end
  if C.BASE_SHIELD_V2_SCHED then BSV2.track(state, world, info, S, now, x2) end
  if C.BASE_SHIELD_V2_STAY then
    local barm = BSV2.base_armour(info)
    local why_leave = BSV2.verdict(state, world, info, S, barm, now, x2)
    -- C.PAD_LEAVE_SURVIVE_TURN: a leave under pill fire (not an enemy tank)
    -- waits on the pad while the exit hits take more than the armour and
    -- staying still gains armour (BSV2.leave_hold); the sustain loop below
    -- keeps refuelling and repairing meanwhile.
    if why_leave and C.PAD_LEAVE_SURVIVE_TURN and why_leave ~= "enemy_tank"
       and BSV2.leave_hold(state, info, S, barm, now, x2, "bsv2", why_leave, nil) then
      -- held: PAD_LEAVE_HOLD logged on change
    elseif why_leave then
      BSV2.leave(state, tmx, tmy, why_leave, now, S, info, x2)
      M.bss_log(state, "leave", "why=" .. why_leave, true)
    elseif C.PAD_LEAVE_SURVIVE_TURN then
      BSV2.leave_hold_reset(state, "bsv2")
    end
  end
  -- C.REFUEL_ANGRY_PILL_MOVE (refuel_angry_move.lua): the shield pill is
  -- angry and a safer base exists: hold the builder sends (he comes back
  -- in first), then leave for that base; no more shield work on this pad.
  if C.REFUEL_ANGRY_PILL_MOVE
     and require("refuel_angry_move").step(state, world, info, S, now,
           x2 or require("live_physics").context(info, {})) then
    M.bss_log(state, "hold", "why=angry_move", true)
    b.mode = "base_shield"
    b.wall_target = nil
    b.bss = { act = "hold", why = "angry_move",
              need = C.BASE_SHIELD_V2_SCHED and C.BSV2_TREE_RESERVE or M.bss_reserve(S) }
    return
  end
  if C.BASE_SHIELD_V2_SCHED then return M.bsv2_sustain(state, world, info, b, S, now, x2) end
  local reserve = M.bss_reserve(S)
  b.need_trees = math.max(b.need_trees or 0, reserve)
  if info.man_status == C.LGM_DEAD then
    M.bss_log(state, "give_up", "why=builder_dead", true)
    S.farm = nil
    return
  end
  local trees = info.trees or 0
  if S.farm and info.man_status == C.LGM_INTANK then
    M.bss_log(state, "farm_return", string.format("forest=(%d,%d) trees=%d->%d",
      S.farm.mx, S.farm.my, S.farm.trees, trees))
    S.farm = nil
  end
  local work, wcost, wkind = M.bss_work(world, S)
  local need = math.max(reserve, wcost or 0)
  local act
  if work and trees >= wcost then
    act = "build"
    -- A wall never built: the tank keeps a way off the pad with the
    -- walls not standing yet up (as base_shield_any_goal asks).
    if wkind == "build" then
      local o2
      for _, w in ipairs(S.walls) do
        local tt = U.ttype(w.mx, w.my)
        if w ~= work and not o2 and tt ~= C.T_BUILDING and tt ~= C.T_HALFBUILD then o2 = w end
      end
      if not M.base_shield_exit_ok(world, tmx, tmy, work.mx, work.my, o2 and o2.mx, o2 and o2.my) then
        M.bss_log(state, "hold", string.format("why=no_exit wall=(%d,%d)", work.mx, work.my), true)
        act = nil
      end
    end
  elseif trees < need then
    if #M.bss_forests(tmx, tmy) > 0 then
      act = "farm"
    else
      M.bss_log(state, "give_up", string.format("why=no_forest trees=%d need=%d", trees, need), true)
      M.bss_no_forest_reject(state, S)
    end
  end
  if not act then return end
  b.mode = "base_shield"
  b.wall_target = (act == "build") and { mx = work.mx, my = work.my } or nil
  b.bss = { act = act, kind = wkind, cost = wcost, need = need }
end

-- -------------------------------------------------------------------------
-- set_mode: call each tick after goal selection to populate state.builder
-- -------------------------------------------------------------------------
function M.set_mode(state, world, info, goal)
  local b    = state.builder
  local kind = goal.kind

  b.mode           = goal_mode(kind, goal)
  b.place_nodispatch = nil -- C.BUILDER_POOL_PLACE_NODISPATCH_IDLE
  b.bg_wall        = nil
  b.spare_panic    = nil
  b.alarm_support  = nil   -- C.ALARM_SUPPORT_PLACE (M.alarm_support_bg)
  b.dead_support   = nil   -- C.DEFEND_DEAD_SUPPORT (M.alarm_support_bg)
  b.target         = nil
  b.need_trees     = 0
  b.defensive_debug = nil
  b.close_shield   = nil
  b._bs_pick       = nil   -- C.BASE_SHIELD_SUSTAIN
  b.bss            = nil
  b.farm_en_route  = nil   -- C.FARM_EN_ROUTE_ONLY (farm_en_route.lua)

  -- Pre-flight tree gather for PPT pill takes. The plan_position substate
  -- transitions here when the bot is short on trees for the planned shield
  -- walls; we want the existing smart gather (Priority 3 in decide()) to
  -- pick a nearby reachable forest. need_trees drives the gate-out at
  -- decide():608.
  if kind == "attack_pill" and goal.substate == "gather_trees" then
    b.mode       = "gather"
    b.need_trees = goal._trees_for_walls or 0
  end
  -- C.FARM_EN_ROUTE_ONLY: the take drives to its standoff short of trees
  -- (attack.lua plan_position set goal._fer_need). decide() may farm a tree
  -- ahead on the path whose trip meets the tank on the way
  -- (farm_en_route.pick). The mode stays as it is.
  if C.FARM_EN_ROUTE_ONLY and kind == "attack_pill" and goal._fer_need
     and goal._is_ppt and not goal._charge_now
     and (goal.substate == "approach" or goal.substate == "plan_position")
     and (info.trees or 0) < goal._fer_need then
    b.farm_en_route = { need = goal._fer_need }
  elseif not (kind == "attack_pill"
              and (goal.substate == "approach" or goal.substate == "plan_position")) then
    b._fer_log = nil   -- the FARM_EN_ROUTE log's edges start again
  end

  -- SEA-PILL HARVEST (capture_pill's deep-sea branch). Three of the substates
  -- are LGM jobs; the rest must keep him aboard (the mine blast kills an LGM
  -- caught in it, and a boarding tank must not leave him on the shore).
  --   seek_trees  -> the ordinary gather machinery, told how much wood the
  --                  mine + boat need (LGM_COST_BOAT 20 + LGM_COST_MINE 1).
  --   lay_mine    -> BUILDMODE_MINE on S.
  --   build_boat  -> BUILDMODE_BUILD on S, which is RIVER by then, and a wall
  --                  on river IS a boat (lgm.c:377).
  if kind == "capture_pill" and goal.sea then
    local sub = goal.substate or ""
    if sub == "seek_trees" then
      b.mode       = "gather"
      b.need_trees = goal.sea.trees_need or (C.SEA_PILL_TREES_TOTAL or 21)
    elseif sub == "lay_mine" then
      b.mode = "sea_mine"
      b.sea_target = { mx = goal.sea.S[1], my = goal.sea.S[2] }
    elseif sub == "build_boat" then
      b.mode = "sea_boat"
      b.sea_target = { mx = goal.sea.S[1], my = goal.sea.S[2] }
    elseif C.BUILDER_FREE_COMBAT_GOALS then
      -- Between its builder jobs the sea plan does not keep him in.
      b.mode = "opportunistic"
    else
      b.mode = "suppressed"
    end
  end

  -- Wall-shield attack: dispatch LGM to build/rebuild wall in specific substates
  if kind == "attack_pill" and goal.substate == "build_walls" then
    print2(string.format("BUILDER_SETMODE sub=build_walls wall_shield=%s wall_mx=%s wall_my=%s",
      tostring(goal.wall_shield), tostring(goal.wall_mx), tostring(goal.wall_my)))
  end
  if kind == "attack_pill" and goal.wall_shield and goal.wall_mx then
    local sub = goal.substate or ""
    if sub == "ws_prebuild" or sub == "ws_rebuild" or sub == "build_walls" then
      -- LGM should go build/rebuild the wall. "build_walls" is the
      -- shield-scan-driven multi-wall build phase from attack.lua —
      -- attack.lua advances goal.wall_mx/my to the next site itself,
      -- so the builder just dispatches whichever target is current.
      b.mode = "wall_shield"
      b.wall_target = { mx = goal.wall_mx, my = goal.wall_my }
      b.target_pill = { mx = goal.mx, my = goal.my }  -- exclude from angry check
      -- PT2_START_BUILDER_SAFE: a v2 take's wall trip that a pill shell
      -- would end is not sent; the wall is dropped from the take's list
      -- (pt2_attack.shield_wall_ok) and he stays in.
      if goal._pt2 and info.man_status == C.LGM_INTANK
         and not require("pt2_attack").shield_wall_ok(state, goal, world, info, state.tick or 0,
                                                      b.wall_target) then
        b.mode = "suppressed"
        b.wall_target, b.target_pill = nil, nil
      end
    elseif sub == "ws_prewait" or sub == "ws_advance" or sub == "ws_engage"
           or sub == "ws_retreat" then
      -- Wall is up / LGM returning / retreating — suppress building
      b.mode = "suppressed"
    end
  end

  -- Pill take v2 background walls (PT2_START_WHILE_BUILDING and
  -- PT2_EXTRA_COVER_WALLS): the builder builds them while the take goes
  -- on. The tank never waits. E5-11: only when the builder is free: in
  -- the tank, on no task (the take's own no-job mode "suppressed"), not
  -- on a place trip. E5-10: b.bg_wall keeps decide's angry-pill and
  -- path-danger checks on and places no carried pill.
  -- PT2_START_BUILDER_SAFE: not on a trip that a pill shell would end, with
  -- the take firing (pt2_attack.bg_trip_ok); he stays in, the take goes on.
  if kind == "attack_pill" and goal._pt2_bg and b.mode == "suppressed"
     and info.man_status == C.LGM_INTANK and not state._place_trip then
    local PA = require("pt2_attack")
    local w = PA.bg_wall(goal, world)
    -- PT2_FAST_SETUP_BUILDER_SAFE: no background wall trip while fast setup
    -- runs (goal._fs). It fires from in_range_position, a BG_TAKE substate,
    -- as shoot_pill (not in BG_TAKE) does. The trip check below gave a
    -- "safe" that came out wrong (20261205_233341_1_shakedown_oil bot0
    -- t=9427: out to (132,131) on pill #15's line, dead at 9555). He stays
    -- in; the walls go out after the take's fire. Logged once per change.
    -- Only in in_range_position, where the run owns the tick (attack.lua).
    if C.PT2_FAST_SETUP_BUILDER_SAFE then
      local fs = goal.substate == "in_range_position" and goal._fs or nil
      local tag = (w and fs) and string.format("%d,%d|%s", w.mx, w.my, tostring(fs.phase)) or nil
      if tag ~= goal._pt2_bsafe_fsbg then
        if tag then
          print2(string.format("PT2_START t=%d bg_wall=(%d,%d) fast setup phase=%s -> hold",
            state.tick or 0, w.mx, w.my, tostring(fs.phase)))
        end
        goal._pt2_bsafe_fsbg = tag
      end
      if fs then w = nil end
    end
    if w and not PA.bg_trip_ok(state, goal, world, info, state.tick or 0, w) then w = nil end
    if w then
      b.mode = "wall_shield"
      b.bg_wall = true
      b.wall_target = { mx = w.mx, my = w.my }
      b.target_pill = { mx = goal.mx, my = goal.my }
    end
  end

  -- Pill placement: dispatch LGM to place pill during dispatch substate
  if kind == "pill_place" and goal.place_mx then
    local sub = goal.substate or ""
    if sub == "dispatch" then
      b.mode = "place_pill"
      b.pill_target = { mx = goal.place_mx, my = goal.place_my }
    end
  end

  -- Base shield: build a wall to block a calm hostile pill while refueling.
  -- goals.lua sets goal.base_shield on the refuel_at_base goal, so the old
  -- kind == "none" test never passed. C.BASE_SHIELD_REFUEL_KIND_FIX also
  -- takes refuel_at_base, with the trees on hand and a way off the base.
  if goal.base_shield and goal.shield_wall_mx then
    if kind == "none" then
      b.mode = "base_shield"
      b.wall_target = { mx = goal.shield_wall_mx, my = goal.shield_wall_my }
    elseif kind == "refuel_at_base" and C.BASE_SHIELD_REFUEL_KIND_FIX
           and (info.trees or 0) >= C.BASE_SHIELD_BUILD_COST then
      local wx, wy = goal.shield_wall_mx, goal.shield_wall_my
      if M.base_shield_exit_ok(world, goal.mx, goal.my, wx, wy) then
        b.mode = "base_shield"
        b.wall_target = { mx = wx, my = wy }
      else
        local seen = state._base_shield_no_exit_seen
        if not seen then seen = {}; state._base_shield_no_exit_seen = seen end
        local k = wy * C.MAP_W + wx
        if not seen[k] then
          seen[k] = true
          print2(string.format("BASE_SHIELD_NO_EXIT t=%d base=(%d,%d) wall=(%d,%d)",
            state.tick or 0, goal.mx or -1, goal.my or -1, wx, wy))
        end
      end
    end
  end
  -- C.BASE_SHIELD_ANY_GOAL: also flee_to_base on its base, and
  -- refuel_at_base on any friendly pad, checked every tick.
  if C.BASE_SHIELD_ANY_GOAL then
    base_shield_any_goal(state, world, info, goal, b)
  end
  -- C.BASE_SHIELD_SUSTAIN: repair, rebuild and harvest for that shield.
  if C.BASE_SHIELD_SUSTAIN then
    M.base_shield_sustain(state, world, info, goal, b)
  end
  -- C.SHIELD_WALL_BEFORE_PAD (shield_first.lua): on the way to a base one
  -- pill reaches, build the planned wall first; the tank holds out of range.
  if C.SHIELD_WALL_BEFORE_PAD then
    local SF = require("shield_first")
    SF.track(state, world, info, goal)
    local P = b.mode ~= "base_shield" and SF.active(state, world, info, goal)
    if P then
      b.mode = "base_shield"
      b.wall_target = { mx = P.todo.mx, my = P.todo.my }
      b.close_shield = nil
      b.need_trees = math.max(b.need_trees or 0, C.BASE_SHIELD_BUILD_COST)
    end
  end

  -- Strategic pill placement: dispatch LGM to place the pill. Normal placement
  -- waits until the tank is within 1 tile for precise positioning; an EMERGENCY
  -- offensive_build (_place_forced) just needs the pill OUT THERE, so it dispatches
  -- the LGM to run to the spot from wherever the tank is. Either way decide()'s
  -- place_pill handler still gates on lgm_can_reach + lgm_path_safe, so it only
  -- actually fires when the LGM can walk there.
  if kind == "place_pill_strategic" and goal.substate == "seek_trees" then
    -- Seek-trees: goal target is a SAFE forest (not a drop spot). Harvest there
    -- until we have enough wood to place ONE pill, then eval flips the goal
    -- back to a real placement. need_trees stops the gather at "enough".
    --
    -- ONE placement, not one per carried pill. The redirect itself already
    -- fires on `trees < PILL_PLACE_TREE_COST` (goals.lua), so asking for
    -- 4 x carried on the way out was a different question from the one that
    -- sent us: it kept the tank in the forest long after it could deploy, and
    -- -- because b.need_trees is the `goal` term of builder_pool.tree_reserve
    -- -- it froze 4 x carried trees against every other job while it did.
    -- 20260903_105448 bot2 carried four. Getting one pill out is the priority;
    -- the next one triggers its own gather.
    b.mode       = "gather"
    b.need_trees = C.PILL_PLACE_TREE_COST or 4
  elseif kind == "place_pill_strategic"
         and (goal.follow_through
              or (state._place_trip and state._place_trip.harvest
                  and info.man_status ~= C.LGM_INTANK)) then
    -- Follow-through hold (goals.lua, PLACE_FOLLOW_THROUGH_COST): the builder
    -- is ALREADY out harvesting the trip tile, so there is nothing here to
    -- dispatch -- goal.mx/my is a hold tile for the TANK, not a drop spot, and
    -- running the branch below would only print PLACE_PILL_SETMODE
    -- "no-dispatch" every tick of the walk (_pp_ok needs LGM_INTANK). The
    -- re-dispatch happens through state._place_resume when the man is back.
    --
    -- The trip flag is tested as well as the goal flag, because goal-change
    -- detection in init.lua only swaps the goal OBJECT when the kind/tile/id
    -- change: when the hold tile IS the trip tile (the tank was further out
    -- than the hold radius) the winner has the same kind and tile as the goal
    -- already running, so the old object -- without follow_through on it -- is
    -- kept. The trip is the ground truth either way, and with the man out
    -- _pp_ok below is false regardless, so this branch changes nothing but the
    -- logging. 20260902_093221 bot2/bot3.
    -- Edge-triggered so a 400-tick harvest is one line, not four hundred.
    local hkey = string.format("%d:%d", goal.trip_mx or goal.mx, goal.trip_my or goal.my)
    if b._ft_hold_key ~= hkey then
      b._ft_hold_key = hkey
      print2(string.format("PLACE_FOLLOW_THROUGH t=%d trip=(%d,%d) hold=(%d,%d) tank=(%d,%d) — holding for the builder, no dispatch",
        state.tick or 0, goal.trip_mx or goal.mx, goal.trip_my or goal.my,
        goal.mx, goal.my,
        bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)))
    end

  elseif kind == "place_pill_strategic" then
    b._ft_hold_key = nil
    local tmx = bit.rshift(info.tankx, 8)
    local tmy = bit.rshift(info.tanky, 8)
    local pdist = U.mdist(tmx, tmy, goal.mx, goal.my)
    -- Send the builder from where we stand when any dispatch trigger fires,
    -- rather than driving onto the spot first. The old rule was pdist <= 1 for
    -- a normal placement, so the tank had to close the distance itself -- and
    -- arriving is what made the answer "no". A healthy bot on safe ground still
    -- drives up and places precisely; only a covered or dangerous placement
    -- forces the stand-off.
    local trigger = M.dispatch_trigger(state, world, goal.mx, goal.my)
    -- PLACE_EMERGENCY_MAX_DIST stays. It is NOT superseded by the triggers:
    -- there are reachable windows where a build goal is active and none of them
    -- fire -- an ally engaging the only nearby enemy removes it from odds
    -- (imdanger 50), or a friendly pill covers us but not the enemy (cover +30,
    -- odds -35 => 45, and the narrowed veto correctly lets the build through).
    -- A healthy bot would then fall back to pdist <= 1 and drive to within one
    -- tile of a spot up to 5 tiles out TOWARD the enemy, which is the failure
    -- this plan opens with. Do not "clean up" this line as redundant.
    -- Focused spike spot (goal._focus_spike, C.FOCUS_SPIKE_ENABLED; nil when
    -- off): always the long send, trigger or not, so the tank stops at
    -- PLACE_DISPATCH_MAX_DIST instead of driving into enemy ground.
    -- decide()'s place_pill checks (lgm_can_reach etc.) still apply.
    -- The long send limit is a builder walk: measured with U.leash_dist
    -- (straight line under BUILDER_LEASH_EUCLID). pdist (Manhattan) stays for
    -- the "on the spot" (<= 1) test. The PLACE_EMERGENCY_MAX_DIST test is a
    -- builder walk too: U.rdist (straight line under C.RANGE_EUCLID, the old
    -- Manhattan pdist with it off; 2026-12-11).
    local ldist = U.leash_dist(tmx, tmy, goal.mx, goal.my)
    local deep_send = goal._focus_spike and trigger == nil and pdist > 1
                      and ldist <= C.PLACE_DISPATCH_MAX_DIST
    -- "cluster" rule: the plan chose a stand place (goal._stand_mx). Send from
    -- it, or from an earlier tile that is no riskier, so the plan and the
    -- send agree on the exposure.
    if deep_send and goal._stand_mx
       and U.mdist(tmx, tmy, goal._stand_mx, goal._stand_my) > 1 then
      local r = require("focus_vote").stand_risk_at(world, info, tmx, tmy)
      if goal._stand_val then
        -- FOCUS_SPIKE_ADAPTIVE_SPOT: the tank tile must be no worse than the
        -- chosen stand place in stand risk + builder run cost.
        r = r + C.FOCUS_SPIKE_LGM_RUN_COST * U.edist(tmx, tmy, goal.mx, goal.my)
        if r > goal._stand_val + 1e-6 then deep_send = false end
      elseif r > (goal._stand_r or 0) + 1e-6 then deep_send = false end
    end
    -- C.PLACE_COVERAGE_DRIVE_CLOSER (Andrew, 2026-12-07;
    -- 20261207_003915_2_shakedown_oil bot1 t=27997): on the "coverage"
    -- trigger only (the spot is under a hostile pill, the tank is not in
    -- danger), drive on toward the spot and send the builder once it is
    -- within PLACE_COVERAGE_SEND_DIST (leash distance) or the tank's own
    -- square is covered too. Before: the builder walked 7.8 tiles from
    -- (117,124) to (122,118) and an enemy tank shot it. "vuln" / "imdanger"
    -- triggers keep the long send.
    local trig_send = trigger ~= nil and ldist <= C.PLACE_DISPATCH_MAX_DIST
    if trig_send and trigger == "coverage" and C.PLACE_COVERAGE_DRIVE_CLOSER
       and ldist > (C.LONG_SEND and require("long_send").cover_dist(state)
                    or C.PLACE_COVERAGE_SEND_DIST or 5)
       and (threat.coverage_at(tmx, tmy) or 0) <= 0 then
      trig_send = false
    end
    -- C.PLACE_FEW_CHOICES_DRIVE_CLOSER: a scan with few scored squares sends
    -- from PLACE_FEW_CHOICES_MAX_SEND or less; the tank drives on and the
    -- replans rescan from closer. Edge-triggered log, one line per target.
    local few_hold = false
    if trig_send and ldist > (C.PLACE_FEW_CHOICES_MAX_SEND or 10)
       and M.few_choices_hold(goal, trigger) then
      trig_send = false
      few_hold = true
      local fkey = string.format("%d:%d", goal.mx, goal.my)
      if b._few_hold_key ~= fkey then
        b._few_hold_key = fkey
        print2(string.format("PLACE_FEW_CHOICES_HOLD t=%d target=(%d,%d) tank=(%d,%d) ldist=%.1f n_cands=%d trigger=%s -> drive closer (send at <= %g)",
          state.tick or 0, goal.mx, goal.my, tmx, tmy, ldist, goal._place_n_cands or -1,
          tostring(trigger), C.PLACE_FEW_CHOICES_MAX_SEND or 10))
      end
    else
      b._few_hold_key = nil
    end
    -- C.LONG_SEND (long_send.lua): with many allied bots a placement on safe
    -- ground goes from a distance too. Only when the builder can walk there;
    -- else the tank drives on, as before.
    local long_send = C.LONG_SEND and trigger == nil and pdist > 1
                      and not goal._focus_spike
                      and ldist <= require("long_send").place_dist(state)
                      and M._lgm_can_reach(info, goal.mx, goal.my)
    local close_enough = (goal._place_forced and U.rdist(tmx, tmy, goal.mx, goal.my) <= C.PLACE_EMERGENCY_MAX_DIST)
                         or trig_send
                         or pdist <= 1
                         or deep_send
                         or long_send
    local _pp_ok = close_enough and (info.carried_pills or 0) > 0
       and info.man_status == C.LGM_INTANK and not info.inboat
    print2(string.format("PLACE_PILL_SETMODE t=%d goal=(%d,%d) tank=(%d,%d) pdist=%d ldist=%.1f emerg=%s carried=%d man=%d inboat=%s%s -> %s", state.tick or 0, goal.mx, goal.my, tmx, tmy, pdist, ldist, tostring(goal._place_forced or false), info.carried_pills or 0, info.man_status or -1, tostring(info.inboat), (goal._focus_spike and " focus_spike=true" or "") .. (few_hold and string.format(" few_choices_hold=%d", goal._place_n_cands or -1) or ""), _pp_ok and "place_pill" or "no-dispatch"))
    -- C.BUILDER_POOL_PLACE_NODISPATCH_IDLE: no send this tick, so the
    -- builder pool may treat the man as idle (builder_pool.eligibility).
    if not _pp_ok and C.BUILDER_POOL_PLACE_NODISPATCH_IDLE then
      b.place_nodispatch = true
    end
    if _pp_ok then
      -- Edge-triggered: one line per (target, trigger), not one per tick the
      -- mode holds (2273 lines for 9 dispatches in 20260831_000722). The
      -- key clears at the bottom of set_mode whenever the mode leaves
      -- place_pill, so a re-dispatch after a return logs again.
      local why = trigger or (deep_send and "focus_spike") or (long_send and "long_send") or "close"
      local dkey = string.format("%d:%d:%s", goal.mx, goal.my, why)
      if b._dispatch_key ~= dkey then
        b._dispatch_key = dkey
        print2(string.format("DISPATCH t=%d target=(%d,%d) reason=%s pdist=%d coverage=%d v=%.1f i=%.1f",
          state.tick or 0, goal.mx, goal.my, why, pdist,
          threat.coverage_at(goal.mx, goal.my) or 0,
          state.vuln or -1, state.imdanger or -1))
        -- Focused spike spot: keep the tank tile the builder left from, for
        -- the event file placed line (focus_vote.note_send).
        if goal._focus_spike then
          require("focus_vote").note_send(state, world, info, goal.mx, goal.my, tmx, tmy,
            goal._stand_mx, goal._stand_my, state.tick or 0)
        end
      end
      b.mode = "place_pill"
      b.pill_target = { mx = goal.mx, my = goal.my }
    end
  end

  -- Defensive build during a fight: if carrying a pill and LGM is in the tank,
  -- send the LGM to place a pill at ±45° from the enemy direction (2-5 tiles
  -- out). The tank keeps doing its thing; the LGM runs out simultaneously.
  -- Fires during attack_tank (we're engaging) AND during an attack_pill take —
  -- there the tank stays on its charge/engage (engage-lock keeps the goal), and
  -- the LGM still drops a guard pill against a tank that's shelling us mid-take
  -- (the old behavior only ran the place as a GOAL, which the engage-lock
  -- rejected, so the panic build never actually happened). For attack_pill we
  -- only fire when the LGM isn't already committed to a wall shield this tick
  -- (b.mode still "suppressed") so the wall-shield take is unaffected.
  local _defbuild_ok = (kind == "attack_tank")
                       or (kind == "attack_pill" and b.mode == "suppressed")
  if _defbuild_ok
     and (info.carried_pills or 0) >= 1
     and info.man_status == C.LGM_INTANK
     and not info.inboat then
    local perc = state.perc
    if perc and perc.enemy_tanks and #perc.enemy_tanks > 0 then
      local tmx = bit.rshift(info.tankx, 8)
      local tmy = bit.rshift(info.tanky, 8)
      local closest_et, closest_dist = nil, math.huge
      for _, et in ipairs(perc.enemy_tanks) do
        if et.dist < closest_dist then closest_dist = et.dist; closest_et = et end
      end
      -- attack_pill take: only panic-build if the tank is actually in shooting
      -- range (it can hit us). A far tank doesn't warrant pulling the LGM out
      -- mid-take. attack_tank always builds — we're already committed to it.
      if closest_et and kind == "attack_pill" then
        local _ex, _ey = closest_et.mx - tmx, closest_et.my - tmy
        if math.sqrt(_ex * _ex + _ey * _ey) > (C.OFF_BUILD_THREAT_RANGE or 8) then closest_et = nil end
      end
      -- Support veto: a healthy friendly pill already in range of the tank IS
      -- the guard we'd be dropping — don't build a second one beside it.
      --
      -- TANK-ONLY here, deliberately: no enemy position is passed. The
      -- offensive build in goals.lua requires the pill to cover both us AND the
      -- enemy, but it can, because an enemy within 8 is its trigger. This path
      -- has NO distance gate on attack_tank (see above — only the attack_pill
      -- branch range-checks), so the triggering enemy is routinely at detection
      -- range, well outside 8 tiles of any pill of ours. Add the second test
      -- here and the veto would almost never fire, and the bot would drop guard
      -- pills in fights where it already has cover.
      if closest_et then
        local _cov = M.nearby_support_pill(world, tmx, tmy)
        if _cov then
          b.defensive_debug = { found = false,
            reason = string.format("covered by pill@(%d,%d) hp=%d", _cov.mx, _cov.my, _cov.health or 0) }
          closest_et = nil
        end
      end
      if closest_et then
        -- Shared NEAREST-first ±45° guard-spot search (same code goals.lua's
        -- offensive_build uses — no more farthest-first drift). Returns the spot + all
        -- considered tiles for the panic_build overlay.
        local found_mx, found_my, found_tier, cands =
          M.guard_build_spot(world, info, tmx, tmy, closest_et.mx, closest_et.my, state)
        if BRAIN_DEBUG_MODE then state._guard_build_viz = { tick = state.tick or 0, spots = cands, best_cx = found_mx, best_cy = found_my, threat_mx = closest_et.mx, threat_my = closest_et.my, tank_mx = tmx, tank_my = tmy } end
        if found_mx then
          b.mode       = "place_pill"
          b.pill_target = { mx = found_mx, my = found_my }
          b.defensive_debug = {
            found    = true,
            mx       = found_mx, my    = found_my,
            tier     = found_tier,
            enemy_mx = closest_et.mx,  enemy_my = closest_et.my,
          }
        else
          b.defensive_debug = { found = false, reason = "no valid spot" }
        end
      else
        -- Keep the cover-dedup reason if that's what nilled closest_et.
        b.defensive_debug = b.defensive_debug or { found = false, reason = "no enemy" }
      end
    else
      b.defensive_debug = { found = false, reason = "no enemy tanks" }
    end
  end

  -- C.PANIC_BUILD_SPARE_PILL: a carried pill with no job goes out now on the
  -- same background drop (M.spare_pill_panic above).
  M.spare_pill_panic(state, world, info, goal, b)

  -- C.ALARM_SUPPORT_PLACE: a carried pill goes on the alarm support pick
  -- near the tank, the tank keeps its goal (M.alarm_support_bg below).
  M.alarm_support_bg(state, world, info, goal, b)

  if kind == "repair_pill" then
    -- Find the pill at this destination to calculate how many trees we need.
    -- Engine: 1 tree restores PILL_REPAIR_AMOUNT(4) armour; the LGM takes
    -- ceil(deficit/4) trees in one trip, so a full repair is at most 4 trees.
    local entries = world.pill_at[goal.my * 256 + goal.mx]
    if entries then
      for _, e in ipairs(entries) do
        b.need_trees = math.ceil(math.max(0, C.PILLS_MAX_HEALTH - e.pill.health)
                                 / (C.PILL_REPAIR_AMOUNT or 4))
        break
      end
    end
    b.target = { mx = goal.mx, my = goal.my }

  elseif kind == "capture_pill" then
    -- Dead pill: no trees needed to pick it up; may need some to repair after placing
    b.target = { mx = goal.mx, my = goal.my }
  end

  -- The place_pill gate-failure count is only meaningful while decide() is
  -- actually evaluating that gate every tick, so drop it the moment the mode
  -- stops being place_pill. This runs last, after every branch above has had its
  -- say about b.mode, and covers more than a goal-kind change: the common case
  -- is the tank drifting outside dispatch range so _pp_ok goes false and the
  -- mode reverts while the SAME placement goal is still active. A count frozen
  -- non-zero would (a) keep init.lua's gate_stalled true, costing a tank that is
  -- genuinely fighting from a different tile its firing-is-progress exemption
  -- and letting it wrongly trip stuck-flee, and (b) resume mid-count when the
  -- tank returns, tripping the breaker early. decide() keys the count on the
  -- drop tile as well, which is what catches a moved target.
  -- Harvest resume (state._place_resume, set by init.lua's trip lifecycle on
  -- the tick the builder returns from a harvest trip with the tile still
  -- valid and within margin): send the builder straight back to place, with
  -- NO pool competition and without touching the tank's goal -- exactly the
  -- way the in-combat guard drop above flips b.mode while the goal stays an
  -- attack. Overrides every branch above. decide()'s gate still runs (trees
  -- are now aboard, reach was just checked); init.lua clears the request when
  -- the command goes out, or drops it after HARVEST_RESUME_MAX_TICKS.
  b.place_resume = nil
  local rs = state._place_resume
  if rs and (info.carried_pills or 0) > 0
     and info.man_status == C.LGM_INTANK and not info.inboat then
    b.mode         = "place_pill"
    b.pill_target  = { mx = rs.mx, my = rs.my }
    b.place_resume = true
    b.spare_panic  = nil   -- a resume keeps the blitz net (no-op with the knob off)
  end

  -- New-pill net (2026-09-25 evening; C.BLITZ_NO_BUILD_ACTIVE,
  -- C.PLACE_PILL_BEHIND_ONLY, C.PLACE_PILL_MAN_PATH_SAFE): every route above
  -- that sends the man to place a NEW pill ends in b.mode = "place_pill"
  -- (strategic dispatch, pill_place, the in-combat guard drop, harvest
  -- resume). A blocked tile drops back to the goal's own mode. Repairs are
  -- a different mode and are not touched. Logs on change only.
  if b.mode == "place_pill" and b.pill_target then
    -- b.spare_panic (C.PANIC_BUILD_SPARE_PILL): no "blitz_active" refusal.
    local why, det = M.place_tile_check(state, world, info,
                       b.pill_target.mx, b.pill_target.my, state.tick or 0,
                       b.spare_panic)
    if why then
      local key = string.format("%s:%d:%d", why, b.pill_target.mx, b.pill_target.my)
      if b._place_block_key ~= key then
        b._place_block_key = key
        print2(string.format("PLACE_BLOCKED t=%d goal=%s tile=(%d,%d) reason=%s %s -> no new pill",
          state.tick or 0, tostring(kind), b.pill_target.mx, b.pill_target.my, why, det or ""))
      end
      b.mode         = goal_mode(kind, goal)
      b.pill_target  = nil
      b.place_resume = nil
    elseif b._place_block_key then
      b._place_block_key = nil
    end
  end

  if b.mode ~= "place_pill" then
    b.place_gate_fails, b.place_gate_key, b.place_gate_tick = nil, nil, nil
    b.place_drive_key, b.place_drive_best = nil, nil
    b._dispatch_key = nil
  end

  -- ── reserve_eta: when will THIS goal want the man? ────────────────────
  -- One number, one comparison. The builder pool launches a side-quest only
  -- if its whole round trip plus BUILDER_POOL_RESERVE_MARGIN fits inside this,
  -- so "the walls are 110 ticks away" and "that rebuild is a 180-tick errand"
  -- resolve without either side knowing about the other.
  --
  -- nil means "this goal will not want him", which is the common case and the
  -- reason the pool is worth having at all. 0 means "now" -- set for the goals
  -- that FEED the pool (repair/defend-repair): they seed their own job, and
  -- while that is pending nothing else may take the man.
  --
  -- The tank-side ETA is the C estimator (cpf.estimate_tank_travel_ticks), the
  -- same one the wall-shield early-advance uses to decide whether the tank
  -- beats the LGM home -- not a distance/speed guess of our own.
  b.reserve_eta = nil
  do
    local rtmx = bit.rshift(info.tankx, 8)
    local rtmy = bit.rshift(info.tanky, 8)
    local dmx, dmy, why
    if kind == "repair_pill" or (kind == "defend_pill" and goal.repair) then
      b.reserve_eta, why = 0, "repair_feeder"
    elseif kind == "attack_pill"
           and (goal.wall_shield or goal._trees_for_walls) then
      -- Walls are planned at the standoff: the man is needed on arrival.
      dmx, dmy, why = goal.standoff_mx or goal.approach_mx,
                      goal.standoff_my or goal.approach_my, "walls_at_standoff"
    elseif kind == "capture_pill" and goal.sea and not goal.sea.done then
      -- Sea plan: the mine and the boat are both LGM work at the firing tile F.
      local F = goal.sea.F
      dmx, dmy, why = F and F[1], F and F[2], "sea_plan"
      if not dmx then b.reserve_eta, why = 0, "sea_plan_no_F" end
    elseif kind == "place_pill_strategic" and (info.carried_pills or 0) > 0 then
      dmx, dmy, why = goal.mx, goal.my, "placement"
    elseif kind == "pill_place" and goal.place_mx then
      dmx, dmy, why = goal.place_mx, goal.place_my, "take_blocker"
    end
    if dmx and dmy then
      if rtmx == dmx and rtmy == dmy then
        b.reserve_eta = 0
      else
        local tt = cpf.estimate_tank_travel_ticks(rtmx, rtmy, dmx, dmy,
                                                  info.inboat and 1 or 0)
        -- -1 = the estimator gave up (unreachable / budget). Treat that as "no
        -- reservation" rather than "immediately": an unreachable standoff is
        -- not a claim on the man, and pretending it is would silence the pool
        -- for the whole time the tank flails at it.
        b.reserve_eta = (tt and tt > 0) and tt or nil
      end
    end
    b.reserve_why = why
  end
end

-- -------------------------------------------------------------------------
-- nearest_forest_near: closest forest tile within 'radius' of (cx, cy)
-- -------------------------------------------------------------------------
local function nearest_forest_near(cx, cy, radius)
  local best_d, best_x, best_y = math.huge, nil, nil
  for dy = -radius, radius do
    for dx = -radius, radius do
      local fx, fy = cx + dx, cy + dy
      if U.in_map(fx, fy) and U.ttype(fx, fy) == C.T_FOREST
         and U.stay_in(fx, fy) then   -- STAY_AREA: no tree outside (off = always true)
        local d = U.rdist(cx, cy, fx, fy)
        if d < best_d then
          best_d = d; best_x = fx; best_y = fy
        end
      end
    end
  end
  return best_x, best_y, best_d
end

-- All forest tiles within `radius` of (cx,cy), NEAREST first (up to max_n). Lets
-- the gather retry a different direction when the closest tree's LGM path is too
-- hot instead of giving up after one try.
local function nearby_forests(cx, cy, radius, max_n)
  local out = {}
  for dy = -radius, radius do
    for dx = -radius, radius do
      local fx, fy = cx + dx, cy + dy
      if U.in_map(fx, fy) and U.ttype(fx, fy) == C.T_FOREST
         and U.stay_in(fx, fy) then   -- STAY_AREA: no tree outside (off = always true)
        out[#out + 1] = { mx = fx, my = fy, d = U.rdist(cx, cy, fx, fy) }
      end
    end
  end
  table.sort(out, function(a, b) return a.d < b.d end)
  if max_n then for i = #out, max_n + 1, -1 do out[i] = nil end end
  return out
end

-- path_checkpoints: collect N evenly-spaced positions along the A* path ahead
-- of the tank by tracing the parent chain.  Cheaper than full path traces
-- because we stop after n entries.  Returns a list of {mx, my} pairs ordered
-- from tank outward (closest first, furthest last).
local function path_checkpoints(state, n)
  local pf = state.pf
  if pf.status ~= "done" or pf.next_mx < 0 then return {} end

  -- C pathfinder doesn't expose its parent chain.  Walk parent if available
  -- (legacy Lua A*), otherwise approximate with straight-line samples from
  -- current position toward destination.
  if pf.parent then
    local dest_key = U.mkey(pf.dest_mx, pf.dest_my)
    local chain = {}
    local cur = dest_key
    local limit = 300
    while cur ~= nil and cur ~= -1 and limit > 0 do
      table.insert(chain, cur)
      cur = pf.parent[cur]
      limit = limit - 1
      if cur == -1 then break end
    end
    local pts = {}
    for i = #chain - 1, 1, -1 do
      table.insert(pts, { U.mkey_x(chain[i]), U.mkey_y(chain[i]) })
      if #pts >= n then break end
    end
    return pts
  end

  -- Straight-line fallback for C pathfinder
  local sx, sy = pf.src_mx, pf.src_my
  local dx, dy = pf.dest_mx, pf.dest_my
  local dist = math.abs(dx - sx) + math.abs(dy - sy)
  if dist == 0 then return {} end
  local pts = {}
  local steps = math.min(dist, n)
  for i = 1, steps do
    local t = i / steps
    local mx = U.mclamp(math.floor(sx + (dx - sx) * t + 0.5))
    local my = U.mclamp(math.floor(sy + (dy - sy) * t + 0.5))
    pts[#pts + 1] = { mx, my }
  end
  return pts
end

-- lgm_can_reach: check if the LGM can walk from the tank to (dmx, dmy).
-- Uses the C tick-by-tick LGM walk simulation. Returns true if reachable.
-- Skips the check for adjacent tiles (distance <= 1) since those are always fine.
local function lgm_can_reach(info, dmx, dmy)
  local tmx = bit.rshift(info.tankx, 8)
  local tmy = bit.rshift(info.tanky, 8)
  if math.abs(dmx - tmx) + math.abs(dmy - tmy) <= 1 then return true end
  -- Bless the DESTINATION tile so it's always steppable in the sim: the LGM
  -- works on its target square (build spot / pill to repair / pickup), so a
  -- live pill or base AT the destination must not self-block. Pills/bases in
  -- the PATH are still blocked (perception stamps them via set_lgm_blocked),
  -- which is the whole point — a friendly pill between us and the spot really
  -- does stop the LGM. An empty build spot is unaffected (already walkable).
  -- C.LGM_TRIP_REAL_START: a centre walk that fails is walked again from
  -- where the engine puts the man down (lgm_walk_from_tank).
  local ticks = lgm_walk_from_tank(info, tmx, tmy, dmx, dmy)
  return ticks ~= -1
end
M._lgm_can_reach = lgm_can_reach   -- unit tests (test_bp_lgm_trip_start.lua)

-- -------------------------------------------------------------------------
-- alarm_support_bg (C.ALARM_SUPPORT_PLACE + C.ALARM_SUPPORT_BG_PLACE,
-- Andrew 2026-12-10; alarm_support.lua): the tank keeps its goal and nav,
-- and the builder alone places a carried pill on the alarm support pick
-- (state._asp_pick, the last placement scan's winner with the alarm
-- support bonus). Called by set_mode after spare_pill_panic, before the
-- harvest resume and the new-pill net (place_tile_check, the path danger
-- check, still runs on this tile). Sends only when all hold:
--   * the goal is not a placement (place_pill_strategic / pill_place: they
--     dispatch themselves) and no other drop has b.mode "place_pill";
--   * the trigger still holds for the pick's pill (alarm, no support);
--   * a pill and trees aboard (or a forest tile), builder in the tank, not
--     in a boat; the tile is still placeable and focus_vote.may_place;
--   * leash distance tank -> tile <= ALARM_SUPPORT_BG_LEASH (never a long
--     send);
--   * builder_keepout.refused is false (enemy tank keep-out, trip limit);
--   * the builder can walk there (lgm_can_reach; one walk sim per tank
--     square and pick).
-- Print2 ALARM_SUPPORT_BG on change only. Knob off: returns at once.
-- C.PLACE_EVAL_AS_IF_BUILDER: with the builder out (alive, not on a place
-- trip) every other check runs as if he were in the tank. When they all
-- pass, nothing is sent: state._as_if_bg asks goal_selection for a
-- rescue_lgm drive to meet him (_as_if_bg_new = a new ask, for the urgent
-- replan). Once he is aboard the normal send above goes.
-- -------------------------------------------------------------------------
function M.alarm_support_bg(state, world, info, goal, b)
  local prev_ask = state._as_if_bg
  state._as_if_bg = nil
  if not (C.ALARM_SUPPORT_PLACE and C.ALARM_SUPPORT_BG_PLACE) then return end
  local pk = state._asp_pick
  -- C.DEFEND_DEAD_SUPPORT: a dead-pill defend picks its own support tile
  -- (dead_support.place_pick: defence of the dead pill only, no designation).
  local dsp = C.DEFEND_DEAD_SUPPORT
              and require("alarm_support").dead_defend_id(state, world) ~= nil
  if dsp then pk = require("dead_support").place_pick(state, world, info, state.tick or 0) end
  if not pk then b._asp_bg_key = nil; return end
  local kind = goal and goal.kind
  if kind == "place_pill_strategic" or kind == "pill_place" then return end
  local now = state.tick or 0
  local tmx = bit.rshift(info.tankx, 8)
  local tmy = bit.rshift(info.tanky, 8)
  local ld = U.leash_dist(tmx, tmy, pk.mx, pk.my)
  local hold
  local as_if = C.PLACE_EVAL_AS_IF_BUILDER and info.man_status == C.LGM_MOVING
                and not state._place_trip
  local asp = require("alarm_support").alarmed(state, world)
  if not (asp and asp.by_id[pk.id]) then hold = "trigger_off"
  elseif b.mode == "place_pill" then hold = "builder_placing"
  elseif (info.carried_pills or 0) < 1 then hold = "no_pill"
  elseif info.man_status ~= C.LGM_INTANK and not as_if then hold = "builder_out"
  elseif info.inboat then hold = "inboat"
  elseif U.ttype(pk.mx, pk.my) ~= C.T_FOREST
         and (info.trees or 0) < (C.PILL_PLACE_TREE_COST or 4) then
    hold = string.format("trees %d<%d", info.trees or 0, C.PILL_PLACE_TREE_COST or 4)
  elseif ld > (C.ALARM_SUPPORT_BG_LEASH or 11) then
    hold = string.format("leash %.1f>%d", ld, C.ALARM_SUPPORT_BG_LEASH or 11)
  elseif not U.is_placeable(pk.mx, pk.my, world) then hold = "not_placeable"
  elseif not pk.dead and not require("focus_vote").may_place(state, world, pk.mx, pk.my) then
    hold = "spike_reserve"
  elseif not (pk.dead and not C.DEFEND_DEAD_SUPPORT_KEEPOUT)
         and require("builder_keepout").refused(state, info, pk.mx, pk.my) then hold = "keepout"
  elseif require("ally_fire_lane").on_lane(state, pk.mx, pk.my, "alarm_support_bg") then
    hold = "ally_fire_lane"
  else
    local rc = b._asp_reach
    if not (rc and rc.tmx == tmx and rc.tmy == tmy and rc.mx == pk.mx and rc.my == pk.my) then
      rc = { tmx = tmx, tmy = tmy, mx = pk.mx, my = pk.my, ok = lgm_can_reach(info, pk.mx, pk.my) }
      b._asp_reach = rc
    end
    if not rc.ok then hold = "unreachable" end
  end
  -- C.PLACE_EVAL_AS_IF_BUILDER: every check passed with the builder out.
  local meet = not hold and info.man_status ~= C.LGM_INTANK
  if meet then
    hold = "builder_out_as_if"
    if not (prev_ask and prev_ask.mx == pk.mx and prev_ask.my == pk.my) then
      state._as_if_bg_new = true
    end
    state._as_if_bg = { tick = now, mx = pk.mx, my = pk.my, id = pk.id }
  end
  local key = string.format("%d,%d|%s|%s", pk.mx, pk.my, tostring(kind),
                            hold and hold:match("^%S+") or "send")
  if b._asp_bg_key ~= key then
    b._asp_bg_key = key
    print2(string.format("ALARM_SUPPORT_BG t=%d goal=%s tile=(%d,%d) pill=#%s tank=(%d,%d) leash=%.1f carry=%d -> %s",
      now, tostring(kind), pk.mx, pk.my, tostring(pk.id), tmx, tmy, ld,
      info.carried_pills or 0,
      meet and "builder out: passes as if in the tank, tank goes to meet him (PLACE_EVAL_AS_IF_BUILDER)"
      or hold and ("hold (" .. hold .. ")") or "builder places, tank keeps its goal"))
  end
  if hold then return end
  b.mode          = "place_pill"
  b.pill_target   = { mx = pk.mx, my = pk.my }
  b.alarm_support = true
  -- C.DEFEND_DEAD_SUPPORT: a support pill for a dead-pill defend gets its
  -- heat + repair once it is up (dead_support.lua).
  if C.DEFEND_DEAD_SUPPORT and asp.by_id[pk.id].dead then
    b.dead_support = true
    require("dead_support").note_send(state, pk.mx, pk.my, asp.by_id[pk.id])
  end
end

-- C.TREPAIR_REACH_CHECK: can the builder still walk to the terrain-repair
-- job tile? Asked by the trepair dispatch in _decide_inner only when every
-- other gate has passed, just before the ROAD order goes out. The verdict is
-- kept on state._trepair_reach for C.TREPAIR_REACH_CACHE_TICKS brain ticks,
-- and asked again when the tank square or the job tile changes. Unreachable:
-- the job ends here (the same 500-tick tile cooldown demine.lua's not-paved
-- retire gives) with one TREPAIR_DONE line. Returns true to dispatch.
-- (20261205_025622 bot0 t=4226: a base_shield wall cut the tank off from the
-- tile, and the man walked into it 11 times until the 400-tick timeout.)
function M.trepair_reach_ok(state, info, tj, now)
  local tmx = bit.rshift(info.tankx, 8)
  local tmy = bit.rshift(info.tanky, 8)
  local rc = state._trepair_reach
  local ok
  if rc and rc.mx == tj.mx and rc.my == tj.my and rc.tmx == tmx and rc.tmy == tmy
     and now >= rc.t and now - rc.t < (C.TREPAIR_REACH_CACHE_TICKS or 25) then
    ok = rc.ok
  else
    ok = lgm_can_reach(info, tj.mx, tj.my)
    state._trepair_reach = { mx = tj.mx, my = tj.my, tmx = tmx, tmy = tmy, t = now, ok = ok }
  end
  if ok then return true end
  state._trepair_cooldown = state._trepair_cooldown or {}
  state._trepair_cooldown[tj.my * 256 + tj.mx] = now + 500
  state._trepair_job = nil
  state._trepair_reach = nil
  print2(string.format("TREPAIR_DONE t=%d tile@(%d,%d) unreachable age=%d",
    now, tj.mx, tj.my, now - (tj.start or now)))
  return false
end

-- Hard validity of a placement tile, the same four facts decide()'s gate
-- checks (terrain/occupancy, mine, map-edge band, builder reach), as one call
-- for the harvest resume. Returns true, or false plus the reason the resume
-- log wants: "occupied" (pill/base/unbuildable terrain), "mine", "edge",
-- "unreachable".
function M.place_tile_valid(info, world, mx, my)
  if not U.in_map(mx, my) or not U.is_placeable(mx, my, world) then
    return false, "occupied"
  end
  if (bit.band(U.traw(mx, my), TERRAIN_MINE_FLAG)) ~= 0 then return false, "mine" end
  local band = C.MAP_EDGE_BAND
  if mx <= band or mx >= (C.MAP_W - band) or my <= band or my >= (C.MAP_W - band) then
    return false, "edge"
  end
  if not lgm_can_reach(info, mx, my) then return false, "unreachable" end
  return true
end

-- nearest_onpath_forest: search for forest tiles within 'radius' of checkpoints
-- along the path ahead.  Looks at tank, next waypoint, AND several steps further
-- ahead so the LGM farms terrain the tank will traverse, not terrain it just left.
-- Returns the forest tile closest to the TANK (minimises LGM travel time).
local function nearest_onpath_forest(state, info, radius)
  local cx = bit.rshift(info.tankx, 8)
  local cy = bit.rshift(info.tanky, 8)
  local best_d, best_x, best_y = math.huge, nil, nil

  local function check(ox, oy)
    local x, y, _ = nearest_forest_near(ox, oy, radius)
    if x then
      local dtank = U.rdist(cx, cy, x, y)
      if dtank < best_d then
        best_d = dtank; best_x = x; best_y = y
      end
    end
  end

  -- Check tank position and up to 5 steps ahead on the planned path
  check(cx, cy)
  local pts = path_checkpoints(state, 5)
  for _, pt in ipairs(pts) do
    check(pt[1], pt[2])
  end

  return best_x, best_y, best_d
end

-- -------------------------------------------------------------------------
-- Dynamic tree reserve for NON-emergency road building. Roads are a luxury
-- (speed-up); never pave with trees that imminent needs will want:
--   TREE_RESERVE base
-- + PILL_PLACE_TREE_COST per carried pill (placing costs 4 wood each —
--   this component is a GUARANTEE: roads must never eat the wood needed to
--   deploy every pill in the tank, so it is never capped)
-- + trees to repair the worst-damaged nearby friendly pill
--   (1 tree = PILL_REPAIR_AMOUNT(4) armour → at most 4 trees,
--   ROAD_RESERVE_REPAIR_RADIUS)
-- The drowning-emergency road bypasses this.
-- -------------------------------------------------------------------------
function M.road_tree_reserve(state, world, info)
  local reserve = C.TREE_RESERVE or 4
  reserve = reserve + (info.carried_pills or 0) * (C.PILL_PLACE_TREE_COST or 4)
  if world and world.pills then
    local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
    local radius = C.ROAD_RESERVE_REPAIR_RADIUS or 20
    local maxhp  = C.PILLS_MAX_HEALTH or 15
    local worst  = 0
    for _, p in pairs(world.pills) do
      if p.owner == "friendly" and (p.health or maxhp) < maxhp
         and U.rdist(tmx, tmy, p.mx, p.my) <= radius then
        local d = maxhp - (p.health or 0)
        if d > worst then worst = d end
      end
    end
    reserve = reserve + math.ceil(worst / (C.PILL_REPAIR_AMOUNT or 4))
  end
  return reserve
end

-- -------------------------------------------------------------------------
-- C.BUILDER_SEND_CERTAIN_DEATH_ONLY (2026-11-04): the one refusal a send
-- keeps about shells. With the knob on, true when a shell already in the air
-- will kill the builder on this errand (danger.lgm_certain_death): it logs
-- one BUILDER_CERTAIN_DEATH line and records the bail "shell_will_hit". With
-- the knob off, always false (the old fire checks run instead).
--
-- job: the danger.JOB_KIND name of the send (C.BUILDER_CERTAIN_DEATH_ENGINE_WALK
-- reads it). nil: the site's job from SEND_SITE_JOB. A site that sends more
-- than one kind of job (the wall-shield slot: a pillbox or a wall; the base
-- shield wall: a wall or a forest clear) passes its job. A wall or pill order
-- on a forest is a farm and a wall on a river a boat: lgm_certain_death makes
-- those changes itself (lgmCheckNewRequest). Not in the table: nil (the
-- legacy walk).
-- -------------------------------------------------------------------------
local SEND_SITE_JOB = {
  road_ahead = "road", water_build = "road", slow_build = "road",
  trepair = "road", setup_road = "road",
  gather = "farm", onpath_farm = "farm", farm_en_route = "farm", base_shield_sustain_farm = "farm",
  sea_mine = "mine",
  sea_boat = "wall",              -- BUILDMODE_BUILD on a river: a boat
  place_pill = "pill", trail_drop = "pill",  -- a pill on a pill: a repair
}
M._SEND_SITE_JOB = SEND_SITE_JOB

-- C.BUILDER_HOLD_UNDER_PILL_FIRE: the sends the hold leaves alone. Each one
-- exists to work under that fire: a player's own place order (goal
-- pill_place), as for the keep-out; the deep-sea pill harvest (sea_mine /
-- sea_boat). The forced wall-shield slot of a pill take, the base shield
-- sustain loop (+ its farm) and the emergency drop beside our tank (goal
-- ._place_forced) are checked like every other send (Andrew 2026-12-11:
-- none of the tactic sends skip the check; hvm1211 g06 bot3 t4455 lost its
-- builder on a forced drop). Knob off: no hold at all, as before.
local PILL_FIRE_EXEMPT_SITE = {
  sea_mine = true, sea_boat = true,
}
function M.pill_fire_exempt(state, site)
  local g = state and state.goal
  if g and g.kind == "pill_place" then
    return true
  end
  if PILL_FIRE_EXEMPT_SITE[site] then return true end
  return false
end

local function send_refused(state, world, info, now, site, x, y, job, quiet)
  state._builder_last_hit = nil
  -- C.CAPTURE_FREE_NO_BUILDER_TRIPS: no new trip on a free capture. Asked
  -- first, so no send check steers the tank for a trip that cannot go.
  local fb = C.CAPTURE_FREE_NO_BUILDER_TRIPS and CKB.free_trip_block(state, info)
  if fb then
    state._builder_no_dispatch = { tick = now, why = fb, site = site,
                                   mode = state.builder and state.builder.mode }
    return true
  end
  -- C.BUILDER_ENEMY_TANK_KEEPOUT (builder_keepout.lua): a visible enemy tank
  -- within the keep-out radius of the target or the walk = no send. Asked
  -- whatever BUILDER_SEND_CERTAIN_DEATH_ONLY says. Exempt: a player's own
  -- place order (goal pill_place) and the emergency drop beside our tank
  -- (goal._place_forced: offensive_build / panic, whose job is to fight
  -- that enemy tank).
  local g = state.goal
  -- C.DEFEND_DEAD_SUPPORT_KEEPOUT false: the dead-pill support send skips
  -- the keep-out too (builder.alarm_support_bg set b.dead_support).
  local ds_free = site == "place_pill" and C.DEFEND_DEAD_SUPPORT
                  and not C.DEFEND_DEAD_SUPPORT_KEEPOUT
                  and state.builder and state.builder.dead_support
  -- C.FIREFIGHT_SEND_CHECKS: state._ff_full_check is set while the
  -- emergency drop asks about a firefight / base square or a guard spot
  -- beyond FIREFIGHT_PANIC_EXEMPT_RADIUS: no _place_forced exemption then.
  local forced_free = site == "place_pill" and g and g._place_forced
                      and not (C.FIREFIGHT_SEND_CHECKS and state._ff_full_check)
  -- C.DOSSIER_SKIP_PANIC_BUILDS: a panic drop is judged without the sniper
  -- dossier (builder_keepout.lua plain_send).
  if C.DOSSIER_SKIP_PANIC_BUILDS and site == "place_pill" and g and g._panic_build then
    require("builder_keepout").mark_panic_build(state, x, y)
  end
  if C.BUILDER_ENEMY_TANK_KEEPOUT and not ds_free
     and not (g and (g.kind == "pill_place" or forced_free))
     and require("builder_keepout").deny(state, info, now, site, x, y) then
    state._builder_no_dispatch = { tick = now, why = "enemy_keepout",
                                   site = site,
                                   mode = state.builder and state.builder.mode }
    return true
  end
  -- C.BUILD_OFF_ALLY_FIRE_LINE (ally_fire_lane.lua): no build on a human
  -- team-mate's fire lane while he attacks a pill. Exempt: a player's own
  -- place order (goal pill_place), inside on_lane.
  if C.BUILD_OFF_ALLY_FIRE_LINE
     and require("ally_fire_lane").on_lane(state, x, y, site) then
    state._builder_no_dispatch = { tick = now, why = "ally_fire_lane", site = site,
                                   mode = state.builder and state.builder.mode }
    return true
  end
  -- C.BUILDER_HOLD_UNDER_PILL_FIRE: no send when a pill shot (one in the
  -- air, or one a pill is predicted to fire at the tank) kills him on his
  -- trip (danger.pill_shot_predict). Otherwise he goes, even under fire.
  -- C.BUILDER_SEND_STEER_PATHS: first try other tank paths; one with no
  -- predicted hit sends him and steers the tank (danger.pill_send_check).
  if C.BUILDER_HOLD_UNDER_PILL_FIRE and not M.pill_fire_exempt(state, site) then
    local j = job or SEND_SITE_JOB[site]
    local res = danger.pill_send_check(state, world, info, now, site, j, x, y)
    if res and res.hit then
      state._builder_no_dispatch = { tick = now, why = "pill_shot", site = site,
                                     mode = state.builder and state.builder.mode }
      return true
    end
  end
  if not C.BUILDER_SEND_CERTAIN_DEATH_ONLY then return false end
  local hit = danger.lgm_certain_death(world, info, x, y,
                                      job or SEND_SITE_JOB[site])
  if not hit then return false end
  state._builder_last_hit = hit
  -- quiet: a candidate-spot search (M.firefight_spot) asks many squares in
  -- one tick; only the spot it keeps or the plain send logs.
  if not quiet then danger.log_certain_death(now, site, x, y, hit) end
  state._builder_no_dispatch = { tick = now, why = "shell_will_hit",
                                 site = site,
                                 mode = state.builder and state.builder.mode }
  return true
end
M._send_refused = send_refused

-- C.BASE_SHIELD_SUSTAIN: the squares a hostile pill's shell at our tank
-- passes over or lands on, as a set (my * 256 + mx = true). Every live
-- non-friendly pill in range of the tank (quick_repair.guns_at) shoots at
-- the tank where it is now; the shell walks from the pill in engine steps
-- (SHELL_SPEED) to where it ends (quick_repair.shell_end: the first square
-- that stops it, a standing wall or forest included, or the tank). A shell
-- that ends on a square marks that square only (lgm.c lgmBlastCatches: a
-- hit on a square kills a builder on that square only). A shell that runs
-- out of range marks every square its blast reaches (lgm_open_blast_catches
-- at the square's nearest point). A shell that ends on the tank marks no
-- blast squares: the builder's walk starts and ends at the tank, and the
-- trip check (M.bss_trip_hit) times that blast. The pill's own square and
-- the tank square (every walk starts there) are left out.
function M.bss_fire_squares(world, info, x)
  local QR = require("quick_repair")
  local tx, ty = info.tankx / 256.0, info.tanky / 256.0
  local range = (x.pill_range or 2048) / 256
  local spd = (C.SHELL_SPEED or 32) / 256
  local set = {}
  local tmx, tmy = math.floor(tx), math.floor(ty)
  for _, g in ipairs(QR.guns_at(world, tx, ty, range)) do
    local e = QR.shell_end(world, g, tx, ty, range, nil, info)
    local ax, ay = e.ex - g.gx, e.ey - g.gy
    local len = math.sqrt(ax * ax + ay * ay)
    local pmx, pmy = math.floor(g.gx), math.floor(g.gy)
    if len > 0.01 then
      local ux, uy = ax / len, ay / len
      local d = 0
      while d <= len do
        local mx, my = math.floor(g.gx + ux * d), math.floor(g.gy + uy * d)
        if not (mx == pmx and my == pmy) and not (mx == tmx and my == tmy) then
          set[my * 256 + mx] = true
        end
        d = d + spd
      end
    end
    if e.sq_mx then
      set[e.sq_my * 256 + e.sq_mx] = true
    elseif e.how == "range" then
      local fx, fy = math.floor(e.ex), math.floor(e.ey)
      for dy = -1, 1 do
        for dx = -1, 1 do
          local sx, sy = fx + dx, fy + dy
          local cx = math.max(sx, math.min(sx + 1, e.ex))
          local cy = math.max(sy, math.min(sy + 1, e.ey))
          if not (sx == pmx and sy == pmy)
             and U.lgm_open_blast_catches((cx - e.ex) * 256, (cy - e.ey) * 256) then
            set[sy * 256 + sx] = true
          end
        end
      end
    end
  end
  return set
end

-- C.BASE_SHIELD_SUSTAIN: the first pill shell that lands on the builder on
-- a trip from the tank square to square w (out, LGM_BUILD_TIME there, home),
-- or nil. The take's builder trip model (pt2_attack.builder_trip_hit, the
-- tank not firing): shells in the air now, and every hostile pill in range
-- firing at the tank on its reload; a wall at w counts as up from the tick
-- he reaches it, so a shell that ends there while he stands on it kills him.
function M.bss_trip_hit(world, info, now, w, x, iv)
  local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  return require("pt2_attack").builder_trip_hit({}, world, info, now, { w }, tmx, tmy, x,
    { fire = false, tx = info.tankx / 256.0, ty = info.tanky / 256.0, iv = iv })
end
-- C.BASE_SHIELD_V2_SCHED: the measured interval of the shield pill, as
-- builder_trip_hit's opts.iv (nil: none measured yet).
function M.bsv2_iv(state)
  local S = state._bss
  local v = C.BASE_SHIELD_V2_SCHED and S and S.v2
  if not (v and v.iv and S.pill) then return nil end
  return { [S.pill.my * 256 + S.pill.mx] = v.iv }
end

-- C.BASE_SHIELD_SUSTAIN choice: the forests the builder may harvest for
-- the shield, nearest first: within LGM_DEPLOY_DIST_REFUEL of the tank
-- square, and not next to it (those squares can shield the pad).
-- C.BASE_SHIELD_NOFOREST_REJECT_TICKS (2026-12-10, debug session
-- 20261209_223606_9_helm100c_g010 bot0 t=185060, 61.7 min): the shield gave
-- up with no_forest on pad (137,130) (trees 0, no forest near) and the
-- refuel pick went straight back to that pad 50 ticks later. Block the pad
-- for refuel for that many brain ticks (U.set_blocked: both refuel picks,
-- nearest_resupply_base and the pool 1 filter, reject a blocked base, and
-- REFUEL_BASE_STICK_MARGIN does not keep it). 0 = off. A block already
-- running is not extended (the give_up repeats while the tank stays).
function M.bss_no_forest_reject(state, S)
  local n = C.BASE_SHIELD_NOFOREST_REJECT_TICKS or 0
  if n <= 0 or not S or not S.bmx then return end
  local now = state.tick or 0
  local key = U.mkey(S.bmx, S.bmy)
  if state.blocked and state.blocked[key] and state.blocked[key] > now then return end
  U.set_blocked(state, key, now + n, "base_shield_no_forest")
  print2(string.format("BASE_SHIELD_NOFOREST_REJECT t=%d pad=(%d,%d) until=%d (BASE_SHIELD_NOFOREST_REJECT_TICKS %d)",
    now, S.bmx, S.bmy, now + n, n))
end

function M.bss_forests(tmx, tmy)
  local deploy = C.LGM_DEPLOY_DIST_REFUEL or 5
  local out = {}
  for _, fc in ipairs(nearby_forests(tmx, tmy, deploy, nil)) do
    if fc.d <= deploy and math.max(math.abs(fc.mx - tmx), math.abs(fc.my - tmy)) > 1 then
      out[#out + 1] = fc
    end
  end
  return out
end

-- C.BASE_SHIELD_SUSTAIN choice: the forest to harvest now, or nil. Takes
-- M.bss_forests in order. A forest is skipped when the builder cannot
-- reach it, or its square or the straight walk there (0.125-tile steps, the
-- tank square left out) is on a pill's shell line (M.bss_fire_squares).
-- Up to LGM_GATHER_RETRIES of the rest are tried: the send must not be
-- refused (enemy tank keep-out, a shell in the air) and no pill shell may
-- land on him on the trip (M.bss_trip_hit). Returns fc, or nil and the
-- counts { forests, line, far, tried, hit }.
function M.bss_pick_forest(state, world, info, now, refuse, x, iv)
  local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  local cands = M.bss_forests(tmx, tmy)
  local r = { forests = #cands, line = 0, far = 0, tried = 0, hit = nil }
  if #cands == 0 then return nil, r end
  local fire = M.bss_fire_squares(world, info, x)
  local spd = (C.SHELL_SPEED or 32) / 256
  local tx, ty = info.tankx / 256.0, info.tanky / 256.0
  local tries = C.LGM_GATHER_RETRIES or 5
  for _, fc in ipairs(cands) do
    if r.tried >= tries then break end
    local on_line = fire[fc.my * 256 + fc.mx] == true
    if not on_line then
      local ax, ay = fc.mx + 0.5 - tx, fc.my + 0.5 - ty
      local len = math.sqrt(ax * ax + ay * ay)
      local d = 0
      while d <= len and not on_line do
        local mx = math.floor(tx + ax * d / len)
        local my = math.floor(ty + ay * d / len)
        if not (mx == tmx and my == tmy) and fire[my * 256 + mx] then on_line = true end
        d = d + spd
      end
    end
    local prot = state._bsv2_protect and state._bsv2_protect[fc.my * 256 + fc.mx]
    if on_line or prot then
      r.line = r.line + 1
    elseif not lgm_can_reach(info, fc.mx, fc.my) then
      r.far = r.far + 1
    else
      r.tried = r.tried + 1
      if not refuse("base_shield_sustain_farm", fc.mx, fc.my) then
        local h = M.bss_trip_hit(world, info, now, { mx = fc.mx, my = fc.my }, x, iv)
        if not h then return fc, r end
        r.hit = h
      end
    end
  end
  return nil, r
end

-- C.BASE_SHIELD_SUSTAIN: decide() for the sustain loop (b.bss, set by
-- M.base_shield_sustain). Returns the builder order, or nil (he waits in
-- the tank; the tank keeps refuelling on its park point).
--   build: repair / rebuild / build the wall b.wall_target, when he can
--     reach it, the send is not refused (enemy tank keep-out, a shell in the
--     air that kills him) and no pill shell lands on him on the trip.
--   farm: the nearest forest within LGM_DEPLOY_DIST_REFUEL that he can
--     reach, not next to the pad (those squares can shield it), with its
--     square and the straight walk there off every pill's shell line to
--     the tank (M.bss_fire_squares; the pad square itself is left out), then
--     the same refuse and trip checks, up to LGM_GATHER_RETRIES forests.
function M.base_shield_sustain_decide(state, world, info, now, refuse)
  local b, S = state.builder, state._bss
  local s = b.bss
  if not S then return nil end
  local x = require("live_physics").context(info, {})
  local trees = info.trees or 0
  local function hit_str(h)
    return string.format("pill#%s shell at %+dt lands (%d,%d) builder (%.1f,%.1f)",
      tostring(h.id), h.t or 0, h.sq_mx or math.floor(h.ex or 0),
      h.sq_my or math.floor(h.ey or 0), h.lx or 0, h.ly or 0)
  end
  if s.act == "hold" then return nil end   -- C.BASE_SHIELD_V2_SCHED: wait in the tank
  local iv = M.bsv2_iv(state)
  if s.act == "build" then
    local w = b.wall_target
    local tt = U.ttype(w.mx, w.my)
    if not lgm_can_reach(info, w.mx, w.my) then
      M.bss_log(state, "hold", string.format("%s wall=(%d,%d) why=no_reach", s.kind, w.mx, w.my), true)
      -- C.BSV2_NO_REACH_LIMIT: the hold's start (M.bsv2_no_reach_limit)
      if C.BSV2_NO_REACH_LIMIT then
        S.nr_since = S.nr_since or now
        S.nr_wall = w.my * 256 + w.mx
      end
      return nil
    end
    if C.BSV2_NO_REACH_LIMIT then S.nr_since, S.nr_wall, S.nr_left = nil, nil, nil end
    if refuse("base_shield_sustain", w.mx, w.my,
              s.kind == "clear" and "farm" or (s.kind == "road" and "road" or "wall")) then
      M.bss_log(state, "hold", string.format("%s wall=(%d,%d) why=refused(%s)", s.kind, w.mx, w.my,
        tostring(state._builder_no_dispatch and state._builder_no_dispatch.why)), true)
      return nil
    end
    local h = M.bss_trip_hit(world, info, now, w, x, iv)
    if h then
      M.bss_log(state, "hold", string.format("%s wall=(%d,%d) why=shell_due %s", s.kind, w.mx, w.my,
        hit_str(h)), string.format("shell_due %d,%d %s", w.mx, w.my, tostring(h.id)))
      return nil
    end
    M.bss_log(state, s.kind, string.format("wall=(%d,%d) tt=%d trees=%d cost=%d",
      w.mx, w.my, tt, trees, s.cost))
    if s.v2 and S.v2 then S.v2.out_kind = s.kind end
    if s.kind == "clear" then
      -- C.BASE_SHIELD_V2_SCHED: harvest the forest wall square, then build.
      state._bsv2_clear_ok = w.my * 256 + w.mx
      return { x = w.mx, y = w.my, action = BUILDMODE_FARM }
    end
    if s.kind == "road" then
      -- C.BSV2_WATER_WALL: the road on the river wall square, then the wall.
      -- wall_step: step 1 of a wall build (C.CAPTURE_KEEP_BUILDER keeps it).
      return { x = w.mx, y = w.my, action = BUILDMODE_ROAD,
               site = "base_shield_sustain", wall_step = true }
    end
    state._wall_shield_dispatch = { tick = now, wx = w.mx, wy = w.my, action = "BUILD" }
    return { x = w.mx, y = w.my, action = BUILDMODE_BUILD }
  end
  -- Harvest.
  local fc, r = M.bss_pick_forest(state, world, info, now, refuse, x, iv)
  if fc and s.v2 then
    -- C.BASE_SHIELD_V2_SCHED: a gap harvest while a wall stands: the trip
    -- must end before the next repair walk (farm_ok); none standing yet:
    -- free to go, the trip check above times the shells.
    -- C.BSV2_SHOVE_PARK_REF: "a wall stands" is judged where the tank
    -- parks (BSV2.front_ref), so a hit that shoved the tank off the
    -- covered point does not skip the gap check (ex13_harvest_off t=2716:
    -- an ally's shell shoved it, left read 0, the farm went out and the
    -- wall fell with the builder away).
    local left = BSV2.shield_left(state, S, info, true)
    if left > 0 then
      local ok, why, trip, gap = BSV2.farm_ok(state, S, info, fc, now, x)
      if not ok then
        M.bss_log(state, "hold", "farm why=" .. tostring(why),
          "farm_v2 " .. tostring(why):match("^%S+"))
        return nil
      end
      S.v2.gap_farms = (S.v2.gap_farms or 0) + 1
      M.bss_log(state, "gap_farm", string.format("forest=(%d,%d) trip=%d gap=%s trees=%d",
        fc.mx, fc.my, trip or -1, tostring(gap), trees))
    end
    S.v2.farm_trips = (S.v2.farm_trips or 0) + (left > 0 and 1 or 0)
    S.v2.out_kind = "farm"
  end
  if fc then
    S.farm = { mx = fc.mx, my = fc.my, trees = trees }
    M.bss_log(state, "farm", string.format("forest=(%d,%d) d=%d trees=%d need=%d",
      fc.mx, fc.my, fc.d, trees, s.need))
    return { x = fc.mx, y = fc.my, action = BUILDMODE_FARM }
  end
  if r.forests == 0 then
    M.bss_log(state, "give_up", string.format("why=no_forest trees=%d need=%d", trees, s.need), true)
    M.bss_no_forest_reject(state, state._bss)
  elseif r.tried == 0 then
    M.bss_log(state, "give_up", string.format("why=no_safe_forest forests=%d on_fire_line=%d unreachable=%d trees=%d need=%d",
      r.forests, r.line, r.far, trees, s.need), true)
  else
    local h = r.hit
    M.bss_log(state, "hold", string.format("farm why=%s tried=%d on_fire_line=%d trees=%d need=%d",
      h and ("shell_due " .. hit_str(h)) or "refused", r.tried, r.line, trees, s.need),
      string.format("farm_hold %s %d %d", h and tostring(h.id) or "refused", r.tried, trees))
  end
  return nil
end

-- -------------------------------------------------------------------------
-- road_ahead: pave the next A* waypoint if it's slow terrain and we have
-- enough trees.  Extracted from the old init.lua inline block.
-- -------------------------------------------------------------------------
local function road_ahead(state, info, now, world)
  if state.pf.next_mx < 0 then return nil end
  if info.inboat then return nil end  -- boat doesn't need roads; LGM dispatch triggers pacing slowdown
  -- Approved reposition pending: keep the LGM IN THE TANK. A luxury road
  -- dispatch here is exactly what wasted the approval window in
  -- 20260703_202213 (lgm_busy on every replan until the approval expired).
  if state._repo_approved_pid then return nil end
  local cur_mx = bit.rshift(info.tankx, 8)
  local cur_my = bit.rshift(info.tanky, 8)
  local nmx, nmy = state.pf.next_mx, state.pf.next_my
  if U.mdist(cur_mx, cur_my, nmx, nmy) > 1 then return nil end
  local next_tt  = U.ttype(nmx, nmy)
  local tree_cost = C.ROAD_BUILD_TERRAIN[next_tt]
  if not tree_cost then return nil end
  if info.trees < tree_cost + M.road_tree_reserve(state, world, info) then return nil end
  if C.BUILDER_SEND_CERTAIN_DEATH_ONLY then
    if send_refused(state, world, info, now, "road_ahead", nmx, nmy) then return nil end
    return { x = nmx, y = nmy, action = BUILDMODE_ROAD, site = "road_ahead" }
  end
  -- Quick reject: if threat_at_tank > 0, the LGM path starting at the tank
  -- tile already exceeds LGM_DANGER_LOW (0), so lgm_path_safe will fail.
  if state.perc and state.perc.threat_at_tank > C.LGM_DANGER_LOW then return nil end
  if not danger.lgm_path_safe_enhanced(info, nmx, nmy, C.LGM_DANGER_LOW, now, world) then
    return nil
  end
  return { x = nmx, y = nmy, action = BUILDMODE_ROAD, site = "road_ahead" }
end

-- -------------------------------------------------------------------------
-- decide: returns a build table {x, y, action} or nil
-- Call once per tick from init.lua after set_mode().
-- -------------------------------------------------------------------------

-- STAY_AREA guard (C.STAY_AREA): the man gets no order on a square outside
-- the area (build, road, farm, mine, pillbox, repair). The bail reason
-- "outside STAY_AREA" lands in state._builder_no_dispatch like every other
-- decline. Off = the inner decision, unchanged.
function M.decide(state, world, info, now)
  local cmd = M._decide_inner(state, world, info, now)
  -- C.CAPTURE_FREE_NO_BUILDER_TRIPS: the catch-all for any send that did
  -- not ask send_refused (capture_keep_builder.free_trip_block).
  if cmd and C.CAPTURE_FREE_NO_BUILDER_TRIPS then
    local fb = CKB.free_trip_block(state, info)
    if fb then
      state._builder_no_dispatch = { tick = now, why = fb,
                                     mode = state.builder and state.builder.mode }
      return nil
    end
  end
  -- C.CAPTURE_KEEP_BUILDER: next to the dead pill on capture_pill (a team
  -- pill only with an enemy tank in gun range), no harvest
  -- (unless trees < one pill) and no road off the tank / next nav square.
  -- Every builder send ends here, so this covers them all. update() runs
  -- every tick so the on / off line is logged when the builder is out too.
  if C.CAPTURE_KEEP_BUILDER then
    local why = CKB.reject(state, info, now, cmd, world)
    if why then
      state._builder_no_dispatch = { tick = now, why = "capture_keep_builder " .. why,
                                     mode = state.builder and state.builder.mode }
      return nil
    end
  elseif state._ckb then
    state._ckb = nil
  end
  -- C.BASE_SHIELD_V2_PLAN: no harvest path cuts the live plan's cover forest
  -- (the schedule's own "clear" order excepted).
  if C.BASE_SHIELD_V2_PLAN and BSV2.farm_blocked(state, cmd) then
    print2(string.format("BASE_SHIELD_V2 reject t=%d farm @(%d,%d) cover forest of the park plan",
      now or 0, cmd.x, cmd.y))
    state._builder_no_dispatch = { tick = now, why = "base_shield_v2 cover forest",
                                   mode = state.builder and state.builder.mode }
    return nil
  end
  if cmd and C.BASE_SHIELD_V2_PLAN then state._bsv2_clear_ok = nil end
  if cmd and cmd.x and cmd.y and not U.stay_in(cmd.x, cmd.y) then
    print2(string.format("STAY_AREA reject t=%d build action=%s @(%d,%d) outside STAY_AREA",
      now or 0, tostring(cmd.action), cmd.x, cmd.y))
    state._builder_no_dispatch = { tick = now, why = "outside STAY_AREA",
                                   mode = state.builder and state.builder.mode }
    return nil
  end
  -- C.PILL_REPAIR_OFF: no order of any kind on a pillbox's square.
  if cmd and C.PILL_REPAIR_OFF then
    for id, p in pairs(world.pills or {}) do
      if p.mx == cmd.x and p.my == cmd.y and not p.in_tank then
        state._builder_no_dispatch = { tick = now, why = "repair_off pill #" .. tostring(id),
                                       mode = state.builder and state.builder.mode }
        return nil
      end
    end
  end
  return cmd
end

M._decide_inner = function(state, world, info, now)
  local b = state.builder

  -- Observability: every silent `return nil` below leaves no trace, which is
  -- why a stalled wall build ("0 BUILT, no skip, no dispatch") is so hard to
  -- diagnose. Record WHY we declined to dispatch so attack.lua's build_walls
  -- stall banner can surface it. Cleared each call; set only on a bail.
  state._builder_no_dispatch = nil
  local function bail(why)
    state._builder_no_dispatch = { tick = now, why = why, mode = b.mode }
    return nil
  end
  -- C.BUILDER_SEND_CERTAIN_DEATH_ONLY: fire_free skips every check below that
  -- is about fire (angry pills, lgm_path_safe_enhanced, threat_at_tank), and
  -- refuse() is asked before each send instead (see send_refused).
  local fire_free = C.BUILDER_SEND_CERTAIN_DEATH_ONLY == true
  local function refuse(site, x, y, job)
    return send_refused(state, world, info, now, site, x, y, job)
  end

  -- Compute LGM ETA when out on a mission (for base departure timing)
  if info.man_status == C.LGM_MOVING then
    local man_mx = bit.rshift(info.man_x, 8)
    local man_my = bit.rshift(info.man_y, 8)
    local tmx = bit.rshift(info.tankx, 8)
    local tmy = bit.rshift(info.tanky, 8)
    local ticks = cpf_lgm_travel_ticks_map(man_mx, man_my, tmx, tmy, 0, 0, 2000, 150)
    b.lgm_eta = ticks > 0 and (now + ticks) or nil
  else
    b.lgm_eta = nil
  end

  -- LGM must be in the tank and available
  if info.man_status ~= C.LGM_INTANK then return bail("lgm_not_in_tank") end

  -- C.REFUEL_ANGRY_PILL_MOVE: no builder trip while the tank drives from an
  -- angry-pill pad to the safer base (refuel_angry_move.lua).
  if C.REFUEL_ANGRY_PILL_MOVE and state._refuel_angry
     and require("refuel_angry_move").hold_builder(state, now,
           bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)) then
    return bail("angry_move_trip")
  end

  -- C.SETUP_NO_WATER (setup_water.lua): road the take's setup leg while
  -- attack.lua holds the tank at the setup point. Above the in-boat bail
  -- (the tank may be parked in its boat on a river setup square: it does
  -- not move until the road is done, so the pacing risk below does not
  -- apply), the next-step-water bail (the next step is the leg's river
  -- square), the builder pool and the "suppressed" bail.
  if C.SETUP_NO_WATER and state._sw_road then
    local sx, sy = require("setup_water").builder_order(state, info, now)
    if sx and not refuse("setup_road", sx, sy) then
      return { x = sx, y = sy, action = BUILDMODE_ROAD, site = "setup_road" }
    end
  end

  -- Never dispatch the LGM while in a boat.  The pacing slowdown drops
  -- the tank below disembark speed, stranding it on water.
  if info.inboat then return bail("inboat") end

  -- Don't dispatch when the next pathfinder step is water — tank is about
  -- to enter a boat and LGM would be stranded immediately.
  local pf = state.pf
  if pf and pf.next_mx and pf.next_mx >= 0 then
    local next_tt = U.ttype(pf.next_mx, pf.next_my)
    if next_tt == C.T_RIVER or next_tt == C.T_DEEPSEA or next_tt == C.T_BOAT then
      return bail("next_step_water")
    end
  end

  local tmx = bit.rshift(info.tankx, 8)
  local tmy = bit.rshift(info.tanky, 8)

  -- Priority 0.3: SEA-PILL HARVEST builds (capture_pill's deep-sea branch).
  -- Highest priority because both are one-shot, plan-critical and already
  -- gated by the substate machine: goals.sea_update only enters lay_mine once
  -- the tank is parked on F with mines >= 1 and all 21 trees in hand, and only
  -- enters build_boat once S has actually flooded to RIVER. Nothing here
  -- decides WHETHER to harvest — it only executes the current substate.
  if b.mode == "sea_mine" or b.mode == "sea_boat" then
    local t = b.sea_target
    if not t then return bail("sea_no_target") end
    if not lgm_can_reach(info, t.mx, t.my) then return bail("sea_lgm_unreachable") end
    if b.mode == "sea_mine" then
      -- Has our mine already gone down? The map's mine FLAG is not a reliable
      -- answer — the brain does not always see its own (tests/sea_pills_D
      -- re-issued BUILDMODE_MINE 2672 times waiting for a bit that never
      -- arrived). Our own mine COUNT dropping is unambiguous, and the terrain
      -- turning to crater/river covers the case where it already blew.
      local sea = state.goal and state.goal.sea
      if sea and sea._mines_at_lay and (info.mines or 0) < sea._mines_at_lay then
        return bail("sea_mine_placed")
      end
      local ptt = U.ttype(t.mx, t.my)
      if ptt == C.T_CRATER or ptt == C.T_RIVER or ptt == C.T_BOAT then
        return bail("sea_already_blown")
      end
      if (bit.band(U.traw(t.mx, t.my), TERRAIN_MINE_FLAG)) ~= 0 then
        return bail("sea_already_mined")
      end
      if (info.mines or 0) < 1 then return bail("sea_no_mines") end
      -- Never lay a mine we cannot set off: the shells are part of the plan's
      -- reserve, and a live mine on our own shore with a dry gun is the worst
      -- state this whole chain exists to avoid.
      local _sg = state._sea_live and state._sea_live.sea
      if _sg and (info.shells or 0) < (_sg.shells_need or 0) then
        return bail("sea_shells_short")
      end
      -- LGM_COST_MINE is 1 tree on top of the boat's 20; refuse to spend the
      -- boat's wood on the mine.
      if (info.trees or 0) < (C.SEA_PILL_TREES_TOTAL or 21) then
        return bail("sea_trees_short")
      end
      if refuse("sea_mine", t.mx, t.my) then return nil end
      print2(string.format("SEA_DISPATCH t=%d action=MINE S=(%d,%d) mines=%d trees=%d",
        now, t.mx, t.my, info.mines or 0, info.trees or 0))
      return { x = t.mx, y = t.my, action = BUILDMODE_MINE }
    else
      if U.ttype(t.mx, t.my) ~= C.T_RIVER then return bail("sea_not_river_yet") end
      -- Wait until the tank is at the water's edge before spending the wood:
      -- the boat has to be stepped onto almost immediately after it appears.
      -- CHEBYSHEV: the boarding tile is often a DIAGONAL neighbour of the
      -- entrance, which Manhattan calls distance 2 — that read as "not
      -- adjacent" and the boat was never built at all.
      if U.cdist(tmx, tmy, t.mx, t.my) > 1 then return bail("sea_boat_not_adjacent") end
      if (info.trees or 0) < (C.SEA_BOAT_TREES or 20) then return bail("sea_trees_short") end
      if refuse("sea_boat", t.mx, t.my) then return nil end
      print2(string.format("SEA_DISPATCH t=%d action=BUILD(boat) S=(%d,%d) trees=%d",
        now, t.mx, t.my, info.trees or 0))
      return { x = t.mx, y = t.my, action = BUILDMODE_BUILD }
    end
  end

  -- SEA-PILL HARVEST tree reserve. Once a sea plan is live its 20-21 trees are
  -- SPOKEN FOR: the boat cannot be built without them and the whole trip is
  -- wasted if they go elsewhere. sea_pills_G parked at its boarding tile with
  -- exactly 20 trees and had them roaded away underneath it, then spent another
  -- 1000 ticks re-harvesting. Everything below this line spends wood, so while
  -- the reserve is not covered, only the sea builds and the gather may run.
  -- The drowning road (Priority 1) is exempt — that one is survival.
  do
    -- Keyed on the LIVE plan (state._sea_live), not on the current goal: the
    -- wood stays spoken for while another goal briefly wins the pool, which is
    -- exactly when it used to get roaded away.
    local sg = state._sea_live and state._sea_live.sea
    if sg and not sg.done and not state.water_build
       and (info.trees or 0) <= (sg.trees_need or 0)
       and b.mode ~= "gather" and b.mode ~= "sea_mine" and b.mode ~= "sea_boat" then
      return bail("sea_trees_reserved")
    end
  end

  -- Priority 0.4 (repair_pill / defend->repair dispatch) HAS MOVED.
  --
  -- It used to sit right here and `return {action = BUILDMODE_PBOX}` on its
  -- own, which made it a SECOND dispatch path: a repair went out with no job
  -- record, no ally claim and no panel row, in parallel with a builder pool
  -- that had no idea it had happened. The whole gate (danger-blended distance
  -- cap, enemy-near hold, under-fire hold, walk sim, REPAIR_DISPATCH_CHECK /
  -- BUILDER_HOLD_UNDER_FIRE / REPAIR_DISPATCH_FIRED) now lives in
  -- builder_pool.repair_feeder, which runs from init.lua before decide() and
  -- SEEDS the pool. The pool's rung (below, between P1b and P2) is the single
  -- executor for every LGM errand: one place issues the order, one place opens
  -- the job + claim, one place logs it. See BUILDER_POOL_PLAN.md section 7.

  -- Priority 0.5: base shield — build wall to block pill fire while on
  -- a base.  Scoped to refuel_at_base + actually sitting on the base
  -- tile: the shield only earns its keep when we're holding still on
  -- the base to recharge.  Outside refuel (e.g. tank parked on a base
  -- mid-attack pursuit) we don't want to spend trees on it.
  -- Triggers ONLY on the tick we take damage (pill just fired → max
  -- window before next shot).  Wall placed on one of the 8 tiles
  -- adjacent to the base.
  local has_base = info.base and info.base.x
  local on_base = has_base and tmx == info.base.x and tmy == info.base.y
  -- C.BASE_SHIELD_ANY_GOAL: flee_to_base counts too (the tank sits on the
  -- base it fled to; on_base below still requires the tank on the pad).
  local is_refueling = state.goal and (state.goal.kind == "refuel_at_base"
    or (C.BASE_SHIELD_ANY_GOAL and state.goal.kind == "flee_to_base"))
  local has_trees = info.trees >= C.BASE_SHIELD_BUILD_COST
  local took_dmg = state.took_damage_this_tick
  local pill_threats_exist = state.perc and state.perc.pill_threats and #state.perc.pill_threats > 0

  -- Always show precondition status on the HUD when near a base
  if BRAIN_DEBUG_MODE and has_base then
    local parts = {}
    parts[#parts + 1] = on_base and "on_base:YES" or string.format("on_base:NO(dist=%d)", has_base and U.mdist(tmx, tmy, info.base.x, info.base.y) or -1)
    parts[#parts + 1] = is_refueling and "refueling:YES" or string.format("refueling:NO(%s)", state.goal and state.goal.kind or "?")
    parts[#parts + 1] = has_trees and string.format("trees:YES(%d)", info.trees) or string.format("trees:NO(%d<%d)", info.trees, C.BASE_SHIELD_BUILD_COST)
    parts[#parts + 1] = took_dmg and "took_dmg:YES" or "took_dmg:NO"
    parts[#parts + 1] = pill_threats_exist and string.format("threats:%d", #state.perc.pill_threats) or "threats:0"
    local all_ok = on_base and is_refueling and has_trees and took_dmg and pill_threats_exist
    local cr, cg = all_ok and 0 or 200, all_ok and 200 or 100
    viz.hud_text("base_shield_viz", 10, 72, "BaseShield: " .. table.concat(parts, " | "), "topleft", cr, cg, 0)
  end

  -- C.BASE_SHIELD_CLOSE_PILL: set_mode's close-pill wall plan (b.close_shield)
  -- is kept; this angle pick would put the wall on another square.
  -- C.BASE_SHIELD_SUSTAIN: the sustain loop's wall (b.bss) is kept too.
  -- C.BASE_SHIELD_V2_PLAN: a live v2 park plan is kept too.
  if on_base and is_refueling and has_trees and took_dmg and not b.close_shield
     and not b.bss and not (C.BASE_SHIELD_V2_PLAN and state._bsv2_park) then
    local bmx, bmy = info.base.x, info.base.y
    local perc = state.perc
    local pill_threats = perc and perc.pill_threats or {}
    local DX8 = { 0, 1, 1, 1, 0, -1, -1, -1 }
    local DY8 = { -1, -1, 0, 1, 1, 1, 0, -1 }
    for _, pt in ipairs(pill_threats) do
      if pt.dist >= C.BASE_SHIELD_MIN_DIST then
        local pm = pt.pill
        -- Try all 8 tiles adjacent to the BASE, pick the one that best
        -- blocks the line from pill to base (smallest angle to pill direction)
        local pill_dir = math.atan(pm.mx - bmx, -(pm.my - bmy))
        local best_wx, best_wy, best_score = nil, nil, math.huge
        -- C.BASE_SHIELD_HIT_ON_LINE (2026-12-11, arenas ex17_seablock_off /
        -- ex17_seablockE_off): only a ring square the pill's shell to the
        -- tank flies over (BSV2.ring_on_line, the base_shield_v2 shell walk)
        -- can take the wall; the angle pick alone put it on the far side
        -- of the pad (east, then south) where it stopped nothing. Pill,
        -- base, boat and deep sea squares are out (goals.refuel_shield_square,
        -- the engine build rules); a river square takes a road, then the
        -- wall (the trees for both). No square on the line: no wall, and
        -- the refuel fire check (refuel_fire_fallback) gives up the pad
        -- with why=no_wall_spot. No engine-exact walk: the old pick.
        local on_line, line_n
        if C.BASE_SHIELD_HIT_ON_LINE and info.tankx then
          local l = BSV2.ring_on_line(pm.mx, pm.my, bmx, bmy, info.tankx, info.tanky)
          if l then
            on_line, line_n = {}, #l
            for _, sk in ipairs(l) do on_line[sk] = true end
          end
        end
        for d = 1, 8 do
          local wx, wy = bmx + DX8[d], bmy + DY8[d]
          if U.in_map(wx, wy) then
            local wtt = U.ttype(wx, wy)
            local usable = not BAD_TERRAIN_FOR_WALL[wtt]
            if on_line then
              local cls = on_line[wy * 256 + wx]
                and require("goals").refuel_shield_square(world, wx, wy) or nil
              usable = (cls == "land" and usable)
                or (cls == "river" and info.trees >= C.BASE_SHIELD_BUILD_COST + C.ROAD_RIVER_COST)
            end
            if usable then
              -- Score: how well does this tile block the pill's line to the base?
              -- Lower = better blocker (closer to the pill direction from base)
              local tile_dir = math.atan(wx - bmx, -(wy - bmy))
              local diff = math.abs(pill_dir - tile_dir)
              if diff > math.pi then diff = 2 * math.pi - diff end
              if diff < best_score then
                best_score = diff
                best_wx, best_wy = wx, wy
              end
            end
          end
        end
        if on_line then
          print2(string.format(
            "BASE_SHIELD_HIT_LINE t=%d pad=(%d,%d) pill=(%d,%d) tank=(%.2f,%.2f) line_ring=%d pick=%s",
            now, bmx, bmy, pm.mx, pm.my, info.tankx / 256, info.tanky / 256, line_n,
            best_wx and string.format("(%d,%d)", best_wx, best_wy) or "none(no_wall_spot)"))
        end
        if best_wx and lgm_can_reach(info, best_wx, best_wy) then
          b.mode = "base_shield"
          b.wall_target = { mx = best_wx, my = best_wy }
          -- Store for persistent visualization
          state._base_shield_viz = {
            wall_mx = best_wx, wall_my = best_wy,
            pill_mx = pm.mx, pill_my = pm.my,
            base_mx = bmx, base_my = bmy,
            anger = pt.anger, dist = pt.dist,
            tick = now,
          }
          if BRAIN_DEBUG_MODE then
            print2(string.format("base_shield: wall@(%d,%d) vs pill@(%d,%d) anger=%.2f dist=%d (just took damage)",
              best_wx, best_wy, pm.mx, pm.my, pt.anger, pt.dist))
          end
          break
        end
      end
    end
  end

  -- Priority 1: emergency road under self when drowning in river
  if state.water_build then
    local bx, by = state.water_build.x, state.water_build.y
    -- Never send the LGM out if an actively-firing (angry) hostile pill is
    -- close by.  Uses state.perc.pill_threats (already filtered to pills
    -- within PILL_RANGE_MAP) instead of scanning world.pills.
    local angry_pill_close = false
    local pill_threats = state.perc and state.perc.pill_threats or {}
    for _, pt in ipairs(pill_threats) do
      if pt.anger > 0.3 and U.rdist(bx, by, pt.pill.mx, pt.pill.my) <= 4 then
        angry_pill_close = true
        break
      end
    end
    if fire_free then
      if refuse("water_build", bx, by) then return nil end
      return { x = bx, y = by, action = BUILDMODE_ROAD, site = "water_build" }
    end
    if not angry_pill_close
       and danger.lgm_path_safe_enhanced(info, bx, by, C.LGM_DANGER_HIGH, now, world) then
      return { x = bx, y = by, action = BUILDMODE_ROAD, site = "water_build" }
    end
    -- Danger too high even for emergency; nothing else is safe to do either
    return nil
  end

  -- Priority 1b: build road under self on slow terrain (swamp/rubble/crater).
  -- LGM stays on the current tile (~44 ticks away), saves ~40 ticks per tile vs raw traversal.
  -- Uses LGM_DANGER_MED: the LGM barely leaves the tank so exposure is short, but being
  -- stuck at speed 3 in swamp under pill fire is worse than the brief LGM risk.  MED (20)
  -- allows builds with a calm pill at 4+ tiles but aborts under heavy/angry fire.
  if state.slow_build and b.mode ~= "suppressed" then
    local bx, by = state.slow_build.x, state.slow_build.y
    if fire_free then
      if not refuse("slow_build", bx, by) then
        return { x = bx, y = by, action = BUILDMODE_ROAD, site = "slow_build" }
      end
    elseif danger.lgm_path_safe_enhanced(info, bx, by, C.LGM_DANGER_MED, now, world) then
      return { x = bx, y = by, action = BUILDMODE_ROAD, site = "slow_build" }
    end
  end

  -- Priority 1c: BUILDER POOL — side-quests for the man (2026-09-02).
  --
  -- Deliberately between the emergency roads (1 / 1b) and the "suppressed"
  -- bail (2). Above 2 because that bail is exactly what used to lose the pill:
  -- a tank correctly finishing a take suppresses the builder, and a four-tree
  -- errand six tiles away never got asked. Below 1 and 1b because drowning and
  -- being stuck at speed 3 are survival, and survival still outranks an errand.
  --
  -- All the deciding happened in builder_pool.update(), which init.lua runs
  -- between set_mode and here: it evaluated the whole eligibility stack (mode
  -- ownership, fire-exchange substates, the tank's under-fire clock, the tree
  -- reserve, ally claims, path safety, reserve_eta vs round trip) and left at
  -- most one winner. This line only turns that winner into an engine action,
  -- so there is one place that issues LGM orders and one place that logs them.
  do
    -- C.BUILDER_POOL_STARTUP_HOLD (2026-12-22, sweepwall p40 t=51): init.lua
    -- zeroes every LGM order while age <= STARTUP_HOLD_TICKS. A pool job
    -- opened then waited 31 ticks for a man who never left (BP_ABORT
    -- no_change). Keep the winner unsent; the pool picks again after the hold.
    local bp = state._builder_pool
    if C.BUILDER_POOL_STARTUP_HOLD and bp and bp.dispatch
       and now - (state.birth_tick or 0) <= (C.STARTUP_HOLD_TICKS or 0) then
      local row = bp.dispatch
      print2(string.format("BP_SEND_DROPPED t=%d job=%s target=(%d,%d) man=%s why=startup_hold",
        now, tostring(row.type), row.mx or -1, row.my or -1, tostring(info.man_status)))
      bp.dispatch = nil
    else
      local bp_cmd = bpool.rung(state, world, info, now)
      if bp_cmd then return bp_cmd end
    end
  end

  -- Priority 1d: C.FARM_EN_ROUTE_ONLY — a pill take driving to its standoff
  -- short of trees farms only a tree ahead on its path whose trip meets the
  -- tank on the way (farm_en_route.lua). Above the "suppressed" bail (the
  -- take's own mode), below the pool's side-quests.
  if b.farm_en_route then
    local maxd = C.LGM_GATHER_MAX_DANGER or 20
    local cmd = require("farm_en_route").pick(state, world, info, now, b, {
      can_reach = lgm_can_reach,
      safe = function(i, mx, my)
        return danger.lgm_path_safe_enhanced(i, mx, my, maxd, now, world)
      end,
      refuse = refuse,
    })
    if cmd then return cmd end
  end

  -- Priority 2: suppressed — no builder activity
  if b.mode == "suppressed" then
    if state.tick % 50 == 0 then
      log.reason("build", { mode = "suppressed", why = "combat/emergency goal" })
    end
    return nil
  end

  -- Priority 2.3: defensive trail dropping — drop a pill behind the tank
  -- while moving through open territory with surplus pills.
  if C.TRAIL_DROP_ENABLED
     and b.mode ~= "suppressed"
     and (info.carried_pills or 0) >= C.TRAIL_DROP_MIN_PILLS
     and info.speed >= C.TRAIL_DROP_MIN_SPEED
     and not info.inboat
     and (not state.trail_drop_cooldown or now >= state.trail_drop_cooldown) then
    local gk = state.goal and state.goal.kind or "none"
    if gk ~= "attack_pill" and gk ~= "pill_place"
       and gk ~= "place_pill_strategic" then
      -- Check no friendly pill within radius
      local tmx = bit.rshift(info.tankx, 8)
      local tmy = bit.rshift(info.tanky, 8)
      local friendly_nearby = false
      for _, p in pairs(world.pills) do
        if p.owner == "friendly" and p.health > 0 then
          if U.rdist(tmx, tmy, p.mx, p.my) <= C.TRAIL_DROP_NO_PILL_RADIUS then
            friendly_nearby = true
            break
          end
        end
      end
      if not friendly_nearby then
        -- Position 2 tiles behind current heading
        local behind_dir = bit.band((info.direction + 128), 0xFF)
        local bmx = U.mclamp(tmx + math.floor(U.bsin(behind_dir) * C.TRAIL_DROP_BEHIND_DIST / 128 + 0.5))
        local bmy = U.mclamp(tmy - math.floor(U.bcos(behind_dir) * C.TRAIL_DROP_BEHIND_DIST / 128 + 0.5))
        -- Forest is refused, not just deprioritised: is_placeable permits it,
        -- but lgmCheckNewRequest (lgm.c:410) rewrites a pill request on forest
        -- into a TREE request, so the builder would chop, return with wood, and
        -- place nothing -- with nothing reported back. This path is latent
        -- today (TRAIL_DROP_ENABLED is false) but the trap is real the moment
        -- it is switched on.
        if (bmx ~= tmx or bmy ~= tmy) and U.is_placeable(bmx, bmy, world)
           and U.ttype(bmx, bmy) ~= C.T_FOREST
           and lgm_can_reach(info, bmx, bmy)
           and not M.place_tile_check(state, world, info, bmx, bmy, now)
           and not refuse("trail_drop", bmx, bmy) then
          state.trail_drop_cooldown = now + C.TRAIL_DROP_COOLDOWN
          log.reason("build", { mode = "trail_drop", behind_mx = bmx, behind_my = bmy })
          return { x = bmx, y = bmy, action = BUILDMODE_PBOX }
        end
      end
    end
  end
  -- Expire trail drop cooldown
  if state.trail_drop_cooldown and now >= state.trail_drop_cooldown then
    state.trail_drop_cooldown = nil
  end

  -- Priority 2.4: pill placement — dispatch LGM to place pill at target
  if b.mode == "place_pill" and b.pill_target then
    local px, py = b.pill_target.mx, b.pill_target.my
    -- Evaluate each gate into a local (preserving short-circuit) so the
    -- diagnostic can show WHICH gate blocked the build.
    local have_pill  = (info.carried_pills or 0) > 0
    -- Placing a pill costs PILL_PLACE_TREE_COST wood — without it the engine
    -- can't build and re-issuing the order just deadlocks (20260707_044217
    -- t=127262: carry=6, tr=0, frozen 764 ticks). Gate on trees; when short, the
    -- seek-trees redirect in goals sends the tank to harvest instead.
    -- Harvest trip: the spot is forest, so the engine will turn this pill
    -- request into a tree harvest (lgmCheckNewRequest, lgm.c:410) and the
    -- builder comes back with the wood, pill still aboard. We are GAINING
    -- trees, not spending them, so the tree gate does not apply --
    -- LGM_GATHER_TREE (4) == PILL_PLACE_TREE_COST (4), the harvest funds the
    -- placement exactly. init.lua's trip lifecycle re-dispatches the place
    -- when the builder returns. (Plan: "Harvest, then place".)
    local is_harvest = U.ttype(px, py) == C.T_FOREST
    local have_trees = is_harvest or (info.trees or 0) >= (C.PILL_PLACE_TREE_COST or 4)
    local can_reach  = have_pill and have_trees and lgm_can_reach(info, px, py)
    local g          = state.goal
    -- Mine and map-edge: the ENGINE refuses to build on either, and the brain
    -- never looked. minesExistPos (lgm.c) sits in the proceed block after the
    -- request switch, so it gates every request kind -- and it returns TRUE
    -- UNCONDITIONALLY inside the map-edge band (global.h), so an edge tile
    -- refuses whether or not a mine is there. Without mirroring both, an edge
    -- placement refuses forever with nothing in the log to say why.
    local edge_band  = px <= C.MAP_EDGE_BAND or px >= (C.MAP_W - C.MAP_EDGE_BAND)
                    or py <= C.MAP_EDGE_BAND or py >= (C.MAP_W - C.MAP_EDGE_BAND)
    -- Same test demine.lua uses: the mine flag on the raw brain-map byte. This
    -- is player-VISIBLE mine knowledge, which is exactly what minesExistPos
    -- checks engine-side, so the brain is not being asked to know more than the
    -- engine does.
    local has_mine   = (bit.band(U.traw(px, py), TERRAIN_MINE_FLAG)) ~= 0
    -- The danger gate is gone: LGM_DANGER_YOLO is a threshold nothing exceeds,
    -- so path_safe is always true and the sample is not even taken.
    --
    -- lgm_path_safe_enhanced samples a STRAIGHT LINE the builder does not walk,
    -- against a danger field built for TANKS -- and pillboxes never target
    -- builders (pillsUpdate picks the closest non-allied TANK), a builder dies
    -- to explosion splash. So it refused on a model that does not apply to the
    -- unit it protects, and it duplicated a judgement the two scores now make
    -- with better information. Being shot at closed it permanently, and being
    -- shot at is exactly when a guard pill on the ground pays.
    --
    -- Early-return rather than sampling a result we ignore.
    local threshold  = C.LGM_DANGER_YOLO
    local path_safe  = true
    local gate_ok    = have_pill and have_trees and can_reach
                       and not has_mine and not edge_band

    -- Gate-failure breaker (see PLACE_GATE_* in constants.lua). Count
    -- CONSECUTIVE refusals of one drop spot so a permanently-refused gate stops
    -- being a silent infinite park. Two scoping rules:
    --   * only counted once we materially could build (pill in hand, wood on
    --     board) — a short-on-trees gate is the seek-trees redirect doing its
    --     job, not a stall, and must not get a good spot blocked;
    --   * only for a real place_pill_strategic GOAL. The offensive_build panic drop
    --     in set_mode also flips b.mode to place_pill while the goal is an
    --     attack — abandoning that spot would abort the attack the tank is
    --     actually committed to.
    local is_place_goal = g ~= nil and g.kind == "place_pill_strategic"
    local gate_stall = is_place_goal and have_pill and have_trees and not gate_ok
    local gkey       = U.mkey(px, py)
    -- Staleness stamp. set_mode clears the count whenever the mode stops being
    -- place_pill, but decide() can also return BEFORE this branch on a tick when
    -- the mode is unchanged — the drowning water_build (Priority 1) and the
    -- slow-terrain road build (Priority 1b) both do. That freezes the count
    -- rather than clearing it. A gap means the refusals are no longer
    -- consecutive, so restart from 1 instead of resuming mid-count. init.lua
    -- reads the same stamp for gate_stalled, so a frozen count can't keep
    -- costing a tank its firing-is-progress exemption while it fights from
    -- somewhere else. Cheap and needs no list of early-return sites.
    local fresh = b.place_gate_tick ~= nil
                  and (now - b.place_gate_tick) <= (C.PLACE_GATE_STALE_TICKS or 2)
    b.place_gate_tick = now
    if not gate_stall then
      b.place_gate_fails, b.place_gate_key = 0, nil
    elseif fresh and b.place_gate_key == gkey then
      b.place_gate_fails = (b.place_gate_fails or 0) + 1
    else
      b.place_gate_key, b.place_gate_fails = gkey, 1
    end
    -- C.PLACE_UNREACH_DRIVE_UP: the man cannot reach this covered spot from
    -- here, but the tank can still drive closer. Getting closer is progress.
    local drive_up = C.PLACE_UNREACH_DRIVE_UP and gate_stall
                     and not has_mine and not edge_band
                     and M.place_drive_up(state, world, info, px, py, can_reach)
    if drive_up then
      local dmx = bit.rshift(info.tankx, 8)
      local dmy = bit.rshift(info.tanky, 8)
      local dpd = U.rdist(dmx, dmy, px, py)
      if M.place_drive_progress(b, gkey, dpd) then
        b.place_gate_fails = 0
        print2(string.format("PLACE_DRIVE_UP t=%d target=(%d,%d) tank=(%d,%d) pdist=%d -> builder cannot reach from here, tank drives closer",
          now, px, py, dmx, dmy, dpd))
      end
    end

    print2(string.format("PLACE_PILL_GATE t=%d target=(%d,%d) carried=%d trees=%d/%d harvest=%s reach=%s mine=%s edge=%s forced=%s resume=%s refused=%d/%d",
      now, px, py, info.carried_pills or 0, info.trees or 0, C.PILL_PLACE_TREE_COST or 4,
      tostring(is_harvest),
      tostring(can_reach), tostring(has_mine), tostring(edge_band),
      tostring((g and g._place_forced) or false),
      tostring(b.place_resume or false),
      b.place_gate_fails or 0, C.PLACE_REFUSE_GIVEUP_TICKS or 100))

    if gate_ok then
      -- C.BUILDER_FIREFIGHT_SPOT: the emergency drop beside our tank
      -- (goal._place_forced: offensive / panic build) with an enemy tank in
      -- view. The firefight squares come FIRST (Andrew 2026-12-11), ahead
      -- of the guard spot the goal named (guard_build_spot, toward the
      -- enemy): behind +-BUILDER_FIREFIGHT_SPOT_ANGLE_DEG from the enemy
      -- first, the first square the same checks pass gets the pill, at most
      -- BUILDER_FIREFIGHT_SPOT_MAX_PER_TICK squares a tick (the top
      -- BUILDER_FIREFIGHT_SPOT_TOP_EVERY_TICK every tick, the rest shuffled). When none of this
      -- tick's squares passes, the guard spot is the fallback.
      local et = C.BUILDER_FIREFIGHT_SPOT and g and g._place_forced
                 and M.firefight_enemy(state, info) or nil
      if et then
        local saved = state._builder_no_dispatch
        local function quiet(site, x, y, job)
          -- C.FIREFIGHT_SEND_CHECKS: these squares get the full send checks
          -- (keep-out and trip race too); a refused one is skipped.
          state._ff_full_check = C.FIREFIGHT_SEND_CHECKS or nil
          local r = send_refused(state, world, info, now, site, x, y, job, true)
          state._ff_full_check = nil
          return r
        end
        -- C.PANIC_DROP_BASE_GUARD: the goal named a square by our base
        -- (goals.lua). The base squares go through the send check first;
        -- the first that passes gets the pill. None passes: the firefight
        -- squares below, as before.
        local gb = g._base_guard
        if gb then
          local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
          local function ok(x, y)
            local steer = state._send_steer
            if not quiet("place_pill", x, y) then return true end
            state._send_steer = steer
            return false
          end
          local bx, by = M.base_guard_spot(world, info, tmx, tmy, et.mx, et.my, state, ok, gb)
          if b._base_guard_log ~= string.format("%d,%d,%s,%s", px, py, tostring(bx), tostring(by)) then
            b._base_guard_log = string.format("%d,%d,%s,%s", px, py, tostring(bx), tostring(by))
            print2(string.format("BASE_GUARD_SPOT t=%d site=firefight base=(%d,%d) goal=(%d,%d) enemy=(%d,%d) -> %s",
              now, gb.mx, gb.my, px, py, et.mx, et.my,
              bx and string.format("send (%d,%d)", bx, by) or "no base square passed the send check: firefight squares"))
          end
          if bx then
            state._builder_no_dispatch = nil
            b.pill_target = { mx = bx, my = by }
            g.mx, g.my = bx, by
            log.reason("build", { mode = "place_pill", why = "base guard spot",
                                   pill_mx = bx, pill_my = by })
            return { x = bx, y = by, action = BUILDMODE_PBOX }
          end
          state._builder_no_dispatch = saved
        end
        local fx, fy, deg, n, rej = M.firefight_spot(state, world, info, now, quiet,
                                                     et.mx, et.my)
        -- Log on change only: the guard spot, the enemy square or the
        -- result moved since the last line (the tried count and the
        -- refusals shuffle every tick, so they are not part of the key).
        -- A gap (a tick where this block did not run, as with the place
        -- gate's PLACE_GATE_STALE_TICKS stamp) clears the key, so a repeat
        -- of the same case later logs again.
        if b._firefight_log_tick == nil
           or (now - b._firefight_log_tick) > (C.PLACE_GATE_STALE_TICKS or 2) then
          b._firefight_log_key = nil
        end
        b._firefight_log_tick = now
        local ff_key = string.format("%d,%d,%d,%d,%s,%s", px, py, et.mx, et.my,
                                     tostring(fx), tostring(fy))
        if b._firefight_log_key ~= ff_key then
          b._firefight_log_key = ff_key
          print2(string.format("BUILDER_FIREFIGHT_SPOT t=%d guard=(%d,%d) enemy=(%d,%d) tried=%d -> %s [%s]",
            now, px, py, et.mx, et.my, n or 0,
            fx and string.format("send (%d,%d) %.0fdeg off behind", fx, fy, deg) or "guard spot",
            M.firefight_rej_str(rej)))
        end
        if fx then
          state._builder_no_dispatch = nil
          b.pill_target = { mx = fx, my = fy }
          g.mx, g.my = fx, fy
          log.reason("build", { mode = "place_pill", why = "firefight spot",
                                 pill_mx = fx, pill_my = fy })
          return { x = fx, y = fy, action = BUILDMODE_PBOX }
        end
        state._builder_no_dispatch = saved
      end
      -- C.FIREFIGHT_SEND_CHECKS: the guard spot is the fallback. Within
      -- FIREFIGHT_PANIC_EXEMPT_RADIUS (euclid squares) of the tank it keeps
      -- the emergency exemption; farther out it gets the full send checks,
      -- and a refused one keeps the pill in the tank this tick.
      local ff_far = false
      if C.FIREFIGHT_SEND_CHECKS and g and g._place_forced then
        local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
        local gd = math.sqrt((px - tmx) ^ 2 + (py - tmy) ^ 2)
        ff_far = gd > (C.FIREFIGHT_PANIC_EXEMPT_RADIUS or 2.0) + 1e-9
        local fkey = string.format("%d,%d,%d,%d,%s", px, py, tmx, tmy, tostring(ff_far))
        if b._ff_send_log ~= fkey then
          b._ff_send_log = fkey
          print2(string.format("FIREFIGHT_SEND_CHECKS t=%d guard=(%d,%d) tank=(%d,%d) dist=%.2f radius=%.1f -> %s",
            now, px, py, tmx, tmy, gd, C.FIREFIGHT_PANIC_EXEMPT_RADIUS or 2.0,
            ff_far and "full send checks" or "emergency exemption"))
        end
      end
      state._ff_full_check = ff_far or nil
      local gref = refuse("place_pill", px, py)
      state._ff_full_check = nil
      if gref then return nil end
      log.reason("build", { mode = "place_pill", why = "placing pill",
                             pill_mx = px, pill_my = py })
      return { x = px, y = py, action = BUILDMODE_PBOX }
    end

    -- Giving up. The gate-failure breaker is gone, so its replacement has to
    -- cover EVERY way a placement can refuse forever. Four do:
    --
    --   (a) a dispatch trigger fired and the builder cannot walk it -- we have
    --       already decided this is not an approach the tank should make, so
    --       "drive closer until it can reach" is not on the table
    --   (b) the tile has a mine
    --   (c) the tile is in the map-edge band
    --   (d) the gate has refused this target for PLACE_REFUSE_GIVEUP_TICKS
    --       consecutive ticks -- unconditional, no trigger required
    --
    -- (d) is not optional. It covers the one corner the others miss: parked,
    -- firing, refused, with no trigger live. A healthy bot with a safe
    -- uncovered spot fires no dispatch trigger (correctly -- it should drive up
    -- and place precisely), and if the spot is water-locked it can never reach
    -- Manhattan 1 where lgm_can_reach returns true unconditionally, so it parks
    -- and the gate refuses forever. The generic stuck detector would normally
    -- clear that after 150 ticks, but fired_this_tick resets stuck_for on every
    -- shot, so a bot shooting back never trips it. That is bot3's death at
    -- 20260827: parked at (126,140), refusal repeating, armour 40 -> 0 with four
    -- pills aboard. 100 ticks is sized against that incident -- bot3 was parked
    -- 155 ticks before dying, so a 2-second trigger leaves room to abandon and
    -- do something else while armour remains.
    --
    -- (a) is read LIVE, not from a stamp on the goal. Panic always implies a
    -- trigger by the threshold algebra (vuln > 30 => threshold < 26 => imdanger
    -- must be under 30 to have panicked; vuln <= 30 => the vuln trigger holds),
    -- and decide() runs the gate on the same tick the goal is elected, so the
    -- first refusal always happens while a trigger is live. Stamping would be
    -- worse than useless -- it would forbid a healthy bot from driving to a
    -- spot that became safe.
    local giveup_reason
    if has_mine then
      giveup_reason = "mine"
    elseif edge_band then
      giveup_reason = "map_edge"
    elseif not can_reach and not drive_up and M.dispatch_trigger(state, world, px, py) then
      giveup_reason = "unreachable"
    elseif (b.place_gate_fails or 0) >= (C.PLACE_REFUSE_GIVEUP_TICKS or 100) then
      giveup_reason = "refused"
    end
    if giveup_reason and is_place_goal then
      -- Block the tile first — the placement scan, the guard-spot search and
      -- the emergency drop all consult state.blocked, so none of them can hand
      -- the same winner straight back — then clear the goal. decide() runs
      -- AFTER goal selection, so clearing takes effect via the urgent replan on
      -- the NEXT tick, not this one.
      U.set_blocked(state, gkey, now + (C.PLACE_GIVEUP_BLOCK_TICKS or 600),
                    "place_giveup_" .. giveup_reason)
      print2(string.format("PLACE_GIVEUP t=%d tile=(%d,%d) reason=%s blocked_until=%d",
        now, px, py, giveup_reason, now + (C.PLACE_GIVEUP_BLOCK_TICKS or 600)))
      attack.clear_attack_goal(state, string.format(
        "place_pill given up at (%d,%d): %s", px, py, giveup_reason))
      b.place_gate_fails, b.place_gate_key = 0, nil
    end
    return nil
  end

  -- C.BASE_SHIELD_SUSTAIN: set_mode's sustain loop (b.bss) owns the builder:
  -- repair, rebuild or harvest, or wait in the tank (nil).
  if b.mode == "base_shield" and b.bss then
    return M.base_shield_sustain_decide(state, world, info, now, refuse)
  end

  -- Priority 2.5: wall-shield / base-shield — build wall at target location
  if (b.mode == "wall_shield" or b.mode == "base_shield") and b.wall_target then
    local wx, wy = b.wall_target.mx, b.wall_target.my
    -- Only build if the tile doesn't already have a wall, and never on a
    -- square with a pill on it (any owner, any health): no wall or pillbox
    -- can go there. The terrain map does not show pills, so ask
    -- pill_cover.pill_on_square.
    local wtt = U.ttype(wx, wy)
    local on_pill = require("pill_cover").pill_on_square(world, wx, wy)
    if on_pill and BRAIN_DEBUG_MODE then
      print2(string.format("BUILDER_WALL_PILL_SKIP t=%d mode=%s wall=(%d,%d) owner=%s hp=%s",
        state.tick or 0, b.mode, wx, wy, tostring(on_pill.owner), tostring(on_pill.health)))
    end
    -- C.SHIELD_SLOT_FIXES: never on a base square either. The brain map
    -- holds a base as T_ROAD, and the engine refuses a build there, so the
    -- builder would be sent every tick and never leave (debug session
    -- 20261205_025622_1_helm_vs_mast_bcb bot1 t=12164..12415). The slot is
    -- passed over as with a pill on it; attack.lua's build_walls queue moves
    -- to the next one. Logged once per square.
    local on_base = C.SHIELD_SLOT_FIXES and world.base_at
                    and world.base_at[wy * C.MAP_W + wx] and true or false
    if on_base then
      local seen = state._wall_base_skip_seen
      if not seen then seen = {}; state._wall_base_skip_seen = seen end
      local k = wy * C.MAP_W + wx
      if not seen[k] then
        seen[k] = true
        print2(string.format("BUILDER_WALL_SKIP t=%d mode=%s wall=(%d,%d) why=base",
          now, b.mode, wx, wy))
      end
    end
    if wtt ~= C.T_BUILDING and wtt ~= C.T_HALFBUILD and not on_pill and not on_base then
      local cost = b.mode == "base_shield" and C.BASE_SHIELD_BUILD_COST
                                             or C.WALL_SHIELD_BUILD_COST
      -- C.BASE_SHIELD_HIT_ON_LINE: a river square (the on-hit pick may
      -- take one) needs a road first (a wall order on river is a boat,
      -- lgm.c:377), so the trees for both.
      local river_road = C.BASE_SHIELD_HIT_ON_LINE and b.mode == "base_shield"
                         and wtt == C.T_RIVER
      if river_road then cost = cost + C.ROAD_RIVER_COST end
      -- Check for angry pills close to the wall tile — if a pill has woken up
      -- (e.g., another player provoked it) the LGM will die in transit.
      -- Exclude the TARGET pill (wall_shield) and the pill we're shielding
      -- against (base_shield) — those are the ones we're trying to block.
      local angry_pill_close = false
      local pill_threats = state.perc and state.perc.pill_threats or {}
      local tp = b.target_pill
      -- For base_shield, the shield pill's position is stored on the goal
      local sp_mx = state.goal and state.goal.shield_wall_mx and state.perc
                    and state.perc.fire_source_mx
      local sp_my = state.perc and state.perc.fire_source_my
      for _, pt in ipairs(pill_threats) do
        -- Skip the target pill (wall_shield) or shield source pill (base_shield)
        if tp and pt.pill.mx == tp.mx and pt.pill.my == tp.my then
          goto next_pill_threat
        end
        if sp_mx and pt.pill.mx == sp_mx and pt.pill.my == sp_my then
          goto next_pill_threat
        end
        if pt.anger > 0.3 and U.rdist(wx, wy, pt.pill.mx, pt.pill.my) <= C.PILL_RANGE_MAP then
          angry_pill_close = true
          break
        end
        ::next_pill_threat::
      end
      local has_trees   = info.trees >= cost
      local can_reach   = lgm_can_reach(info, wx, wy)
      -- Used to log every 50 ticks; now fires every entry so we see
      -- the WHOLE gate-evaluation history for a stalling wall_shield,
      -- not just a 1-second sample. Cheap and BRAIN_DEBUG_MODE-gated.
      if BRAIN_DEBUG_MODE then
        print2(string.format("BUILDER_WALL_CHECK t=%d wall=(%d,%d) tt=%d trees=%d/%d reach=%s mode=%s force=%s",
          state.tick or 0, wx, wy, wtt, info.trees, cost,
          tostring(can_reach), b.mode, tostring(b.mode == "wall_shield")))
      end
      -- Exclude the target pill's own per-tile contribution from the
      -- safety check — we're committed to killing it, so its danger
      -- footprint shouldn't bully our LGM dispatch within its own
      -- range. Mirrors goals.lua's self_dr trick. tp is the
      -- target_pill set above when mode == "wall_shield".
      local excl_mx = tp and tp.mx or nil
      local excl_my = tp and tp.my or nil
      local path_safe   = can_reach and
                          danger.lgm_path_safe_enhanced(info, wx, wy,
                              C.LGM_DANGER_HIGH, now, world,
                              excl_mx, excl_my)
      -- Wall-shield builds for an in-progress pill take are FORCED:
      -- the take strategy is already committed to walking into pill
      -- fire, the wall is what makes that survivable, and risking
      -- the LGM to get it up is part of the deal. Gates 1 (angry
      -- pill in range) and 4 (LGM path danger) are bypassed — only
      -- the hard-physical gates 2 (trees on hand) and 3 (LGM can
      -- physically reach the tile) still apply. base_shield (the
      -- refuel-defense variant) keeps full safety.
      -- E5-10: a pill take v2 background wall (b.bg_wall) is not forced.
      local force_mode = (b.mode == "wall_shield") and not b.bg_wall
      -- E5-10: a background wall keeps both checks, also with fire_free.
      local safety_ok  = force_mode or (fire_free and not b.bg_wall)
        or (not angry_pill_close and path_safe)

      -- Pillbox-as-blocker: if the bot has carried pills on hand,
      -- spend up to PILLBOX_BLOCKERS_MAX of them on the closest shield
      -- slots instead of building walls. A pillbox is a much better
      -- blocker than a wall — it actively shoots back at enemies. Only
      -- applies to wall_shield (attack_pill); base_shield keeps its
      -- defensive-wall economy. PBOX placement doesn't need trees, but
      -- the engine refuses on FOREST tiles so we still farm those first.
      local PILLBOX_BLOCKERS_MAX = 2
      local pbox_used = (state.goal and state.goal._pillbox_blockers_used) or 0
      -- E5-10: never a carried pill on a background wall
      -- A new pill costs PILL_PLACE_TREE_COST trees (engine
      -- LGM_COST_PILLNEW); with fewer the engine refuses the order, and
      -- each refused try would still use up a pbox_used slot.
      local can_pbox = b.mode == "wall_shield" and not b.bg_wall
                       and (info.carried_pills or 0) > 0
                       and (info.trees or 0) >= (C.PILL_PLACE_TREE_COST or 4)
                       and pbox_used < PILLBOX_BLOCKERS_MAX
                       and wtt ~= C.T_FOREST
                       and can_reach
                       and safety_ok
      -- A pillbox blocker is a NEW pill: not on a live blitz shot line
      -- (C.PILL_PLACE_AVOID_BLITZ_LINE). The slot then falls through to the
      -- wall build below, exactly as with no pill in hand.
      if can_pbox then
        local sq = require("squad")
        local bl = sq.blitz_shot_lines(state, world, now, info.player_number)
        -- C.SHIELD_SLOT_FIXES: our own line (who = "self": our spot -> the
        -- target pill) does not count for the take's own shield slot. A
        -- slot next to the pill is almost always on it, and the planned shot
        -- from the aim point passes beside the blocker. Ally lines still count.
        if bl and C.SHIELD_SLOT_FIXES then
          local kept = {}
          for _, ln in ipairs(bl) do
            if ln.who ~= "self" then kept[#kept + 1] = ln end
          end
          bl = (#kept > 0) and kept or nil
        end
        local hit = bl and sq.tile_on_blitz_line(world, bl, wx, wy, now)
        if hit then
          can_pbox = false
          print2(string.format("PLACE_BLITZ_LINE t=%d site=pillbox_blocker tile=(%d,%d) on %s line (%.2f,%.2f)->pill(%d,%d) -> wall instead",
            now, wx, wy, hit.who, hit.fx, hit.fy, hit.pmx, hit.pmy))
        end
      end
      -- FOCUS_SPIKE_ALL_AGGRO: the carried pills are for the spike while a
      -- plan is active. The slot falls through to the wall build below.
      if can_pbox and not require("focus_vote").may_place(state, world, wx, wy) then
        can_pbox = false
        require("focus_vote").note_reserve(state, info, wx, wy, now, "pillbox_blocker")
      end
      -- Certain death on the slot: no pillbox, no farm, no wall this tick.
      if (can_pbox or (has_trees and can_reach and safety_ok))
         and refuse(b.mode, wx, wy, can_pbox and "pill" or "wall") then
        return nil
      end
      if can_pbox then
        -- NOTE: this is "attempts dispatched", not "blockers actually
        -- placed". If the engine refuses the action or the LGM dies
        -- in transit, this slot won't be retried — attack.lua's
        -- wall_build iterator advances on T_PILLBOX/T_BUILDING/
        -- T_HALFBUILD so a failed PBOX dispatch leaves the slot in
        -- its original terrain and the iterator stays put, calling
        -- back with a fresh PBOX attempt next tick UNLESS we've
        -- already burned both attempts here. Acceptable trade
        -- because losing 2 carried pills to LGM deaths is itself a
        -- signal the position is too dangerous.
        state.goal._pillbox_blockers_used = pbox_used + 1
        log.reason("build", { mode = b.mode,
                              why = "drop pillbox as wall blocker",
                              wall_mx = wx, wall_my = wy,
                              blockers_used = state.goal._pillbox_blockers_used })
        state._wall_shield_dispatch = { tick = now, wx = wx, wy = wy, action = "PBOX" }
        return { x = wx, y = wy, action = BUILDMODE_PBOX }
      end

      if has_trees and can_reach and safety_ok then
        -- Forest in the way? The engine can't drop a wall on T_FOREST;
        -- BUILDMODE_BUILD there just clears the trees, no wall goes up.
        -- Dispatch FARM first to harvest, then the next builder tick
        -- will see grass/road and dispatch the actual BUILD. Two
        -- separate LGM round-trips, but the wall_shield idx in attack.lua
        -- only advances on T_BUILDING/T_HALFBUILD so it'll keep
        -- targeting the same tile until the wall is genuinely up.
        if river_road then
          log.reason("build", { mode = b.mode, why = "road on river before wall",
                                wall_mx = wx, wall_my = wy })
          print2(string.format(
            "BUILDER_WALL_DISPATCH t=%d mode=%s action=ROAD wall=(%d,%d) tt=%d trees=%d/%d reach=%s (river: road, then wall)",
            state.tick or 0, b.mode, wx, wy, wtt, info.trees, cost, tostring(can_reach)))
          state._wall_shield_dispatch = { tick = now, wx = wx, wy = wy, action = "ROAD" }
          -- wall_step: step 1 of a wall build (C.CAPTURE_KEEP_BUILDER keeps it).
          return { x = wx, y = wy, action = BUILDMODE_ROAD, site = "wall_river_road", wall_step = true }
        end
        if wtt == C.T_FOREST then
          log.reason("build", { mode = b.mode, why = "harvest forest before wall",
                                wall_mx = wx, wall_my = wy })
          if BRAIN_DEBUG_MODE then
            print2(string.format(
              "BUILDER_WALL_DISPATCH t=%d mode=%s action=FARM wall=(%d,%d) tt=%d trees=%d/%d reach=%s",
              state.tick or 0, b.mode, wx, wy, wtt, info.trees, cost, tostring(can_reach)))
          end
          state._wall_shield_dispatch = { tick = now, wx = wx, wy = wy, action = "FARM" }
          return { x = wx, y = wy, action = BUILDMODE_FARM }
        end
        local why = b.mode == "base_shield" and "building wall to protect refuel"
                                              or "building wall for pill attack"
        log.reason("build", { mode = b.mode, why = why, wall_mx = wx, wall_my = wy })
        if BRAIN_DEBUG_MODE then
          print2(string.format(
            "BUILDER_WALL_DISPATCH t=%d mode=%s action=BUILD wall=(%d,%d) tt=%d trees=%d/%d reach=%s",
            state.tick or 0, b.mode, wx, wy, wtt, info.trees, cost, tostring(can_reach)))
        end
        state._wall_shield_dispatch = { tick = now, wx = wx, wy = wy, action = "BUILD" }
        return { x = wx, y = wy, action = BUILDMODE_BUILD }
      end
      -- Stash gate failure on state so the brain can surface it (and
      -- the upcoming on-screen viz can read it). Also persist the most
      -- recent skip reason for trace logs / a future overlay.
      state._wall_shield_skip = {
        tick           = now,
        wx             = wx, wy = wy,
        angry_pill_close = angry_pill_close,
        has_trees      = has_trees,
        trees_have     = info.trees,
        trees_need     = cost,
        can_reach      = can_reach,
        path_safe      = path_safe,
        force_mode     = force_mode,
      }
      log.reason("build_skip", {
        mode = b.mode, wall_mx = wx, wall_my = wy,
        angry = angry_pill_close,
        trees = string.format("%d/%d", info.trees, cost),
        reach = can_reach, safe  = path_safe,
        force = force_mode,
      })
      if BRAIN_DEBUG_MODE then
        local parts = {}
        if angry_pill_close then parts[#parts + 1] = "ANGRY_PILL" end
        if not has_trees    then parts[#parts + 1] = string.format("TREES(%d/%d)", info.trees, cost) end
        if not can_reach    then parts[#parts + 1] = "NO_REACH" end
        if not path_safe    then parts[#parts + 1] = "UNSAFE_PATH" end
        print2(string.format(
          "BUILDER_WALL_SKIP t=%d mode=%s wall=(%d,%d) tt=%d force=%s reasons=%s",
          state.tick or 0, b.mode, wx, wy, wtt, tostring(force_mode),
          (#parts > 0 and table.concat(parts, "+") or "(none — already built?)")))
      end
    end
    -- Wall already exists or can't build safely — fall through to default.
    -- If we got here in wall_shield mode WITHOUT stashing a skip this tick,
    -- the wall-build block never ran — i.e. b.wall_target was nil (the
    -- attack.lua build_walls -> set_mode handshake didn't line up).
    if b.mode == "wall_shield" then
      if not (state._wall_shield_skip and state._wall_shield_skip.tick == now) then
        return bail(b.wall_target and "wall_shield_already_built" or "wall_shield_no_target")
      end
      return nil
    end
    -- base_shield: wall built or unsafe; fall through to repair_nearby / road-ahead
  end

  -- Priority 3: gather — need trees before we can execute the plan
  if b.mode == "gather" and info.trees < b.need_trees then
    -- Mild pill danger on the harvest path is fine (<= LGM_GATHER_MAX_DANGER); we
    -- only refuse heavy fire. If the CLOSEST tree's path is too hot / unreachable,
    -- retry the next-nearest (a different direction) up to LGM_GATHER_RETRIES
    -- before giving up. reason stays nil when a dispatch succeeds. Diagnostic
    -- print2 (reason-change throttled) explains a stuck gather; stripped from opt.
    local cx, cy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
    local maxd   = C.LGM_GATHER_MAX_DANGER or 20
    -- gather_trees holds the tank still, so the LGM can walk the larger STATIONARY
    -- deploy distance (LGM_DEPLOY_DIST_REFUEL, ~5) rather than the 3-tile moving
    -- cap — otherwise a take whose only wood is 4-5 tiles off never gets a shield
    -- (the bot just sat with the trees just out of reach). Search box matches so
    -- those farther trees are even found.
    local deploy = C.LGM_DEPLOY_DIST_REFUEL or 5
    local radius = math.max(C.FARM_GATHER_RADIUS or 3, deploy)
    local reason
    if not fire_free and state.perc and state.perc.threat_at_tank > maxd then
      -- Tank tile itself too hot — the LGM starts here, so no path can be safe.
      reason = string.format("threat_at_tank=%.1f > LGM_GATHER_MAX_DANGER=%d", state.perc.threat_at_tank, maxd)
    else
      local cands = nearby_forests(cx, cy, radius, C.LGM_GATHER_RETRIES or 5)
      if #cands == 0 then
        reason = string.format("no forest within radius=%d", radius)
      else
        for _, fc in ipairs(cands) do
          if fc.d <= deploy
             and lgm_can_reach(info, fc.mx, fc.my)
             and (fire_free
                  or danger.lgm_path_safe_enhanced(info, fc.mx, fc.my, maxd, now, world))
             and not refuse("gather", fc.mx, fc.my) then
            b._gather_diag = nil
            return { x = fc.mx, y = fc.my, action = BUILDMODE_FARM }
          end
        end
        reason = string.format("no safe forest in %d tries (nearest@(%d,%d) d=%d; need deploy<=%d, danger<=%d)",
          #cands, cands[1].mx, cands[1].my, cands[1].d, deploy, maxd)
      end
    end
    -- Reason-change throttled so a steady block logs once, not every tick.
    if b._gather_diag ~= reason then
      b._gather_diag = reason
      print2(string.format("GATHER_BLOCKED t=%d trees=%d/%d %s", now, info.trees or 0, b.need_trees or 0, reason))
    end
    -- No safe/reachable forest; don't fall through to road building (don't burn
    -- trees on roads while we still need them for the mission).
    return nil
  end

  -- Priority 3.5: parallel terrain-repair job (demine.lua) — pave the target
  -- crater/rubble/flood-water tile while the tank carries on with its goal,
  -- same fire-and-forget shape as farming. Sits below plan-driven dispatches
  -- (wall shield, pill place, gather-for-plan) and above the opportunistic
  -- farm so an active job wins the LGM slot over topping up trees. Gates
  -- re-checked every tick: terrain still needs a road, trees still cover it,
  -- walk still safe. demine.lua owns the job lifecycle (paved / timeout /
  -- enemy-near / left-behind).
  local tj = state._trepair_job
  if tj and not state._repo_approved_pid  -- hold LGM for an approved reposition
     and not (state.goal and state.goal.kind == "capture_base") then  -- no tile repairs mid base-race
    local ttt  = U.ttype(tj.mx, tj.my)
    local tcost = C.ROAD_BUILD_TERRAIN[ttt]
    if tcost and (info.trees or 0) >= tcost + M.road_tree_reserve(state, world, info)
       and (fire_free
            or danger.lgm_path_safe_enhanced(info, tj.mx, tj.my, C.LGM_DANGER_LOW,
                                             now, world))
       and not refuse("trepair", tj.mx, tj.my) then
      -- C.TREPAIR_REACH_CHECK: an unreachable tile ends the job (see
      -- M.trepair_reach_ok) and falls through to farming etc.
      if not C.TREPAIR_REACH_CHECK or M.trepair_reach_ok(state, info, tj, now) then
        return { x = tj.mx, y = tj.my, action = BUILDMODE_ROAD, site = "trepair" }
      end
    end
    -- Job blocked this tick (trees/safety): fall through to farming etc.;
    -- demine.lua times the job out if it never becomes dispatchable.
  end

  -- Priority 4: opportunistic on-path farm
  -- Applies in "gather" (already stocked) and "opportunistic" modes.
  -- Only fills to TREE_OPPORTUNISTIC_MAX so we don't over-farm.
  -- Radius is kept small (FARM_OPPORTUNISTIC_RADIUS) to limit pacing slowdown:
  -- the LGM must be able to farm and catch up before the tank moves far.
  -- Enemy-nearby brake: within FARM_ENEMY_AVOID_DIST tiles of a hostile tank,
  -- only opportunistically farm when we're critically low on trees (< MIN) —
  -- otherwise keep the LGM in the tank rather than expose it / stall near a threat.
  local _enemy_near = state.perc and state.perc.nearest_hostile_tank
                      and (state.perc.nearest_hostile_tank.dist or 1e9) <= (C.FARM_ENEMY_AVOID_DIST or 10)
  if (b.mode == "gather" or b.mode == "opportunistic")
     and info.trees < C.TREE_OPPORTUNISTIC_MAX
     and not info.inboat
     -- Approved reposition pending: no opportunistic farm top-ups — the LGM
     -- must stay in the tank so the move can actually start (mission gathers
     -- for wall shields etc. dispatch elsewhere and are unaffected).
     and not state._repo_approved_pid
     -- capture_base is a RACE: LGM farm dispatches pace the tank down and
     -- delay the grab. No auto farming while driving to take a base.
     and not (state.goal and state.goal.kind == "capture_base")
     -- C.DEFEND_DEAD_PILL (2026-12-14, g18 pill #14): no farm trip while we
     -- defend our dead pill (or the DEFEND_DEAD_SWAP_TO_CAPTURE latch holds):
     -- the builder is the one who rebuilds it, and the tank must not wait.
     and not (C.DEFEND_DEAD_PILL and (state._dd_swap
              or (state.goal and state.goal.kind == "defend_pill" and state.goal.dead_pill)))
     and not (_enemy_near and (info.trees or 0) >= (C.FARM_ENEMY_MIN_TREES or 4)) then
    -- C.BUILDER_NO_IDLE_FARM_UNDER_FIRE: this top-up is an idle harvest (a
    -- gather that still needs trees returned above), so it waits out the
    -- fire once the tank holds the minimum. The road ahead may still go.
    local farm_age, farm_min = danger.idle_farm_blocked(state, info, now)
    if farm_age then
      local key = string.format("%d>=%d", info.trees or 0, farm_min)
      if b._idle_farm_diag ~= key then
        b._idle_farm_diag = key
        print2(string.format("IDLE_FARM_UNDER_FIRE t=%d site=onpath_farm fire_age=%d trees=%d >= %d -- no idle harvest",
          now, farm_age, info.trees or 0, farm_min))
      end
      return road_ahead(state, info, now, world)
    end
    b._idle_farm_diag = nil
    -- C.ALLY_READY_NO_FARM: no harvest while an ally attacks the pill with us.
    if require("ally_ready").no_farm(state, world, now) then
      return road_ahead(state, info, now, world)
    end
    -- Quick reject: any threat at tank tile means lgm_path_safe(LOW) will fail
    if not fire_free and state.perc and state.perc.threat_at_tank > C.LGM_DANGER_LOW then
      return road_ahead(state, info, now, world)
    end
    -- Wider radius when stationary at refuel base — tank isn't moving so
    -- LGM has time to walk further without pacing issues.
    local is_refuel_stationary = state.goal and state.goal.kind == "refuel_at_base"
        and info.speed == 0
        and (bit.rshift(info.tankx, 8)) == (state.goal.mx or -1)
        and (bit.rshift(info.tanky, 8)) == (state.goal.my or -1)
    local farm_radius = is_refuel_stationary and C.FARM_REFUEL_RADIUS
                                              or C.FARM_OPPORTUNISTIC_RADIUS
    local deploy_dist = is_refuel_stationary and C.LGM_DEPLOY_DIST_REFUEL
                                              or C.LGM_DEPLOY_DIST
    local fx, fy, fd = nearest_onpath_forest(state, info, farm_radius)
    if fx and fd <= deploy_dist
       and lgm_can_reach(info, fx, fy)
       and (fire_free
            or danger.lgm_path_safe_enhanced(info, fx, fy, C.LGM_DANGER_LOW, now, world))
       and not refuse("onpath_farm", fx, fy) then
      return { x = fx, y = fy, action = BUILDMODE_FARM }
    end
  end

  -- Priority 5: repair nearby friendly pill (repair_nearby mode)
  -- TODO: scan world.pills for nearest friendly pill with health < PILLS_MAX_HEALTH
  -- within LGM_DEPLOY_DIST, dispatch LGM to repair it.

  -- Default: road ahead of current path
  return road_ahead(state, info, now, world)
end

return M
