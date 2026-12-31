-- =========================================================================
-- lgm_bless.lua -- the builder's "blessed square" for the walk-home sim
-- (C.LGM_STRANDED_BLESS_DISPATCH, Andrew, Nov 21: "Yes").
--
-- The engine lets the builder walk off the square of his own job at
-- man_speed_refuel_base, even when that square is solid for him (a pill he
-- just put down or repaired, a wall, a boat). lgm.c lgmNewPrimaryRequest
-- sets blessX/blessY to the job square for:
--   LGM_PILL_REQUEST      (BUILDMODE_PBOX; a pill order on forest with no
--                          pill becomes a tree order: no bless)
--   LGM_BUILDING_REQUEST  (BUILDMODE_BUILD; on forest it becomes a tree
--                          order: no bless; on river it becomes a boat
--                          order: bless)
--   LGM_ROAD_REQUEST      (BUILDMODE_ROAD) only when the square is river
-- and not for tree (BUILDMODE_FARM) or mine (BUILDMODE_MINE) orders.
-- lgmReturn clears the bless as soon as he is off that square.
--
-- The stranded check (goals.lua) and loaded_no_lgm_eval called the walk sim
-- with no blessed square, so a builder standing on the pill he just put
-- down read "cannot move" on the first step: a false "stranded" and a
-- rescue_lgm drive (grass demo try3, Nov 20; 62 of 86 rescue starts in two
-- 90000-tick Oil Rig games).
--
-- A builder on a solid square that is NOT his job square (for example a pill
-- someone else put down on him) gets no bless, as in the engine: he is
-- really stranded.
-- =========================================================================

local bit = require("bitcompat")
local C = require("constants")
local U = require("util")
local print2 = require("print2")

local M = {}

-- Does the engine bless the job square for this order? Decided at dispatch
-- time from the terrain then. `has_pill`: a pill (any owner) on the square.
function M.blessed_order(action, tt, has_pill)
  if action == BUILDMODE_PBOX then
    return not (tt == C.T_FOREST and not has_pill)
  elseif action == BUILDMODE_BUILD then
    return tt ~= C.T_FOREST
  elseif action == BUILDMODE_ROAD then
    return tt == C.T_RIVER
  end
  return false   -- BUILDMODE_FARM, BUILDMODE_MINE, anything else
end

-- For the dispatch record in init.lua (state._lgm_dispatch.bless).
function M.for_dispatch(action, mx, my, world)
  local W = require("world")
  local has_pill = world ~= nil and world.pill_at ~= nil and W.pill_at(world, mx, my) ~= nil
  return M.blessed_order(action, U.ttype(mx, my), has_pill)
end

-- The blessed square to pass to cpf_lgm_travel_ticks for the builder now at
-- square (mx, my): his job square while he stands on it and the order is
-- one the engine blesses; else 0, 0 (no bless). With the knob off, 0, 0.
function M.square(state, mx, my)
  if not C.LGM_STRANDED_BLESS_DISPATCH then return 0, 0 end
  local d = state and state._lgm_dispatch
  if d and d.bless and d.x == mx and d.y == my then return mx, my end
  return 0, 0
end

-- C.LGM_FROZEN_FETCH (Dec 5 2026, shakedown 20261205_184430 oil, bot1): is
-- the builder out walking but not moving at all? Called every tick while
-- man_status == LGM_MOVING. Returns true while he is "frozen".
--
-- The case: he parachuted onto the square of our own pill (#9 at
-- (120,129)). lgm.c sets onTop, and lgmReturn then lets him walk only
-- inside that square (and onto a joining pill, wall or enemy base); his
-- own square's man speed is 0 (MAP_MANSPEED_TPILLBOX), so the normal step
-- never takes him off it. He walks to the edge that faces the tank and
-- stays there until the tank comes within lgm_return_tolerance (128 wu)
-- of him. The brain reads his place from lgmGetMX/PX: x - 1 and y - 2,
-- rounded down to a game pixel (16 wu). At the west or north edge of the
-- pill square (x = 30720) that reads one pixel into the next square
-- (30704 = (119,129), road). The walk sim from there finds a way home, so
-- the stranded flag cleared (LGM_STRANDED_CLEAR) and lgm_walled_kind said
-- nil, and the bot waited for him for 32,000 ticks.
--
-- A builder out walking always changes position in a few ticks (a job
-- takes LGM_BUILD_TIME 20 ticks). If the reported place stays the same for
-- C.LGM_FROZEN_TICKS brain ticks, he is stuck where the engine holds him,
-- whatever the brain map says. Then the flag latches until he is back in
-- the tank, or until he is more than C.LGM_FROZEN_RELEASE_WU from the
-- latch point on either axis (he walks away for real). The slide along
-- the pill edge as the tank comes near is less than that, so the latch
-- holds through it. A gap of more than 50 ticks between calls (he was in
-- the tank, or dead) starts the count again.
function M.update_frozen(state, info, now)
  if not C.LGM_FROZEN_FETCH then
    state._lgm_frozen = nil
    return false
  end
  local x, y = info.man_x or 0, info.man_y or 0
  local f = state._lgm_frozen
  if not f or not f.seen or now - f.seen > 50 then
    state._lgm_frozen = { x = x, y = y, since = now, seen = now }
    return false
  end
  f.seen = now
  if f.latched then
    local rel = C.LGM_FROZEN_RELEASE_WU or 384
    if math.max(math.abs(x - f.lx), math.abs(y - f.ly)) > rel then
      f.latched = nil
      f.x, f.y, f.since = x, y, now
      if BRAIN_DEBUG_MODE then
        print2(string.format("LGM_FROZEN_RELEASE t=%d man=(%d,%d) wpos=(%d,%d)",
          now, bit.rshift(x, 8), bit.rshift(y, 8), x, y))
      end
      return false
    end
    return true
  end
  if x ~= f.x or y ~= f.y then
    f.x, f.y, f.since = x, y, now
    return false
  end
  if now - f.since >= (C.LGM_FROZEN_TICKS or 150) then
    f.latched = true
    f.lx, f.ly = x, y
    if BRAIN_DEBUG_MODE then
      print2(string.format("LGM_FROZEN t=%d man=(%d,%d) wpos=(%d,%d) still=%d ticks tank=(%d,%d)",
        now, bit.rshift(x, 8), bit.rshift(y, 8), x, y, now - f.since,
        bit.rshift(info.tankx or 0, 8), bit.rshift(info.tanky or 0, 8)))
    end
    return true
  end
  return false
end

-- The stranded check from goal_selection (goals.lua, Override 0), moved
-- here unchanged apart from the bless square and the re-check, so the unit
-- test can run it. Called every tick while the builder is out walking
-- (man_status == LGM_MOVING). Sets state.lgm_stranded and
-- state._lgm_stranded_factors (read by the rescue gate and the viz).
function M.update_stranded(state, info, lgm_mx, lgm_my, tmx, tmy, lgm_dist, now, in_build_dispatch)
  -- C.LGM_FROZEN_FETCH: a builder who has not moved for LGM_FROZEN_TICKS is
  -- stranded, whatever the walk sim says, and the recheck below may not
  -- clear him while he stays frozen. The rescue override then drives the
  -- tank to his reported place, and lgmReturn takes him in once the tank is
  -- within 128 wu of him. Also through the build-dispatch carve-out: that
  -- carve-out is for a pathfind that may be wrong for a few ticks, and a
  -- builder who stands still for 3 seconds is a fact.
  if M.update_frozen(state, info, now) then
    state.lgm_stranded = true
    state.builder.lgm_nearby = false
    local fac = state._lgm_stranded_factors or {}
    fac.frozen = true
    fac.frozen_since = state._lgm_frozen and state._lgm_frozen.since
    fac.lgm_dist = lgm_dist
    fac.updated_tick = now
    state._lgm_stranded_factors = fac
    return
  end
  if state._lgm_stranded_factors then state._lgm_stranded_factors.frozen = nil end
  -- C.LGM_STRANDED_BLESS_DISPATCH: the walk sim gets
  -- the builder's job square as the blessed square while he stands on
  -- it, as the engine does, so a builder on the pill or wall he just
  -- built is not "stranded". 0, 0 with the knob off (the old way).
  local bless_mx, bless_my = M.square(state, lgm_mx, lgm_my)
  -- C.LGM_STRANDED_RECHECK: while the flag is set, run the same walk
  -- at the same 50-tick cadence and clear the flag once he can walk
  -- home again. Goal selection then drops rescue_lgm the normal way.
  -- A walled builder keeps the flag (the walled check below sets it
  -- again on every pass).
  if state.lgm_stranded and C.LGM_STRANDED_RECHECK and not state.lgm_walled then
    if not state.lgm_stranded_check_tick
       or now - state.lgm_stranded_check_tick >= 50 then
      state.lgm_stranded_check_tick = now
      local ticks = cpf_lgm_travel_ticks(
        info.man_x, info.man_y, info.tankx, info.tanky,
        bless_mx, bless_my, 2000, 150)
      if state._lgm_stranded_factors then
        state._lgm_stranded_factors.recheck_ticks = ticks
        state._lgm_stranded_factors.recheck_tick = now
      end
      if ticks ~= -1 then
        state.lgm_stranded = nil
        print2(string.format("LGM_STRANDED_CLEAR t=%d man=(%d,%d) tank=(%d,%d) walk=%d ticks bless=(%d,%d)",
          now, lgm_mx, lgm_my, tmx, tmy, ticks, bless_mx, bless_my))
      end
    end
  elseif not state.lgm_stranded and not in_build_dispatch then
    if not state.lgm_stranded_check_tick
       or now - state.lgm_stranded_check_tick >= 50 then
      state.lgm_stranded_check_tick = now
      local ticks = cpf_lgm_travel_ticks(
        info.man_x, info.man_y, info.tankx, info.tanky,
        bless_mx, bless_my, 2000, 150)
      if ticks == -1 then
        state.lgm_stranded = true
      end

      -- Smart pickup: if LGM is nearby and arriving soon, don't rescue
      state.builder.lgm_nearby = false
      if ticks and ticks > 0 and lgm_dist <= C.LGM_NEARBY_TILES
         and ticks < C.LGM_NEARBY_ARRIVAL_TICKS then
        state.builder.lgm_nearby = true
        state.builder.lgm_arrival_ticks = ticks
        state.lgm_stranded = false
      end
      -- Stash the per-factor result for the V dialog "LGM stranded
      -- dbg" overlay (drawn next to the LGM in init.lua). Read by
      -- the LGM viz code, never affects logic here.
      state._lgm_stranded_factors = {
        path_ticks    = ticks,
        path_fail     = (ticks == -1),
        build_suppress = false,  -- only set true on the suppression branch
        nearby_carve  = state.builder.lgm_nearby or false,
        lgm_dist      = lgm_dist,
        updated_tick  = now,
        bless_mx      = bless_mx,
        bless_my      = bless_my,
      }
    end
  elseif in_build_dispatch then
    -- Suppressed branch: still expose the suppression to the viz so
    -- the user can see WHY the rescue check isn't firing.
    state._lgm_stranded_factors = {
      path_ticks    = nil,
      path_fail     = false,
      build_suppress = true,
      nearby_carve  = false,
      lgm_dist      = lgm_dist,
      updated_tick  = now,
    }
  end
end

-- =========================================================================
-- C.LGM_RESCUE_REAL_SQUARE (2026-12-19, hvm21 g45 bcb p1, 36 min).
--
-- The engine sends the builder's place as lgmGetMX/PX(x - 1) and
-- lgmGetMY/PY(y - 2), each rounded down to a 16-WU game pixel (lgm.c). So
-- from the reported (man_x, man_y) his true place is
--   x in [man_x + 1, man_x + 16],  y in [man_y + 2, man_y + 17].
-- Right at the left or top edge of a square that reads one square left or
-- up. In g45 he stood at true y 32768 on grass (114,128), under the
-- building (114,127), and read (114,127).
-- =========================================================================

local function man_walk(world, x, y)
  local W = require("world")
  if world and world.pill_at and W.pill_at(world, x, y) then return false end
  return (C.MAN_SPEED[U.ttype(x, y)] or 0) > 0
end

-- The builder's real square and world place: mx, my, wx, wy, moved.
-- The reported square stays when he can stand on it, when a pill stands on
-- it (the on-pill rules in goals.lgm_walled_kind own that case; with
-- C.LGM_RESCUE_PILL_EDGE only when no square below or right fits) or when
-- it is his blessed job square. Else the square his true place can be in that
-- he can stand on: one down, one right, or both, in that order. The world
-- place is the reported one, moved just enough to be inside that square.
-- Knob off: the reported place, moved = false.
function M.real_place(state, info, world)
  local x, y = info.man_x or 0, info.man_y or 0
  local mx, my = bit.rshift(x, 8), bit.rshift(y, 8)
  if not C.LGM_RESCUE_REAL_SQUARE or (mx == 0 and my == 0) then return mx, my, x, y, false end
  local W = require("world")
  -- C.LGM_RESCUE_PILL_EDGE: a reported pill square is checked like any
  -- square he cannot stand on (the blessed check below still keeps his job
  -- square), so the square below or right that he stands on wins.
  local on_pill = world and world.pill_at and W.pill_at(world, mx, my)
  if man_walk(world, mx, my) or (on_pill and not C.LGM_RESCUE_PILL_EDGE) then
    return mx, my, x, y, false
  end
  local bx = M.square(state, mx, my)
  if bx ~= 0 then return mx, my, x, y, false end
  local mx2 = bit.rshift(x + 16, 8)
  local my2 = bit.rshift(y + 17, 8)
  local cands = {}
  if my2 ~= my then cands[#cands + 1] = { mx, my2 } end
  if mx2 ~= mx then cands[#cands + 1] = { mx2, my } end
  if mx2 ~= mx and my2 ~= my then cands[#cands + 1] = { mx2, my2 } end
  for _, c in ipairs(cands) do
    if man_walk(world, c[1], c[2]) then
      return c[1], c[2], math.max(x + 1, c[1] * 256), math.max(y + 2, c[2] * 256), true
    end
  end
  return mx, my, x, y, false
end

-- The rescue drive target: smx, smy (the square the tank drives to), nwx,
-- nwy (the world point steering closes on), rmx, rmy (his real square).
-- His real square when a tank can drive on it. Else the nearest square
-- next to him (8 around) that a tank can drive on, that the tank's path
-- slate reaches and from which his straight walk reaches the tank
-- (steering.rescue_line_clear); its centre is the world point. None: his
-- real square, as before. Same result for the whole think (cached).
-- Knob off: his reported square and place.
function M.rescue_target(state, info, world)
  local now = state.tick or 0
  local c = state._rescue_tgt
  if c and c.tick == now and c.mx0 == info.man_x and c.my0 == info.man_y then
    return c.smx, c.smy, c.nwx, c.nwy, c.rmx, c.rmy
  end
  local rmx, rmy, rwx, rwy, moved = M.real_place(state, info, world)
  local smx, smy, nwx, nwy = rmx, rmy, rwx, rwy
  local stand = nil
  if C.LGM_RESCUE_REAL_SQUARE and not (rmx == 0 and rmy == 0) then
    local W = require("world")
    local function drive(x, y)
      if not U.in_map(x, y) then return false end
      if world and world.pill_at and W.pill_at(world, x, y) then return false end
      return (C.TERRAIN_COST_LAND[U.ttype(x, y)] or 9999) < 9999
    end
    if not drive(rmx, rmy) and not info.inboat then
      local cpf = require("cpathfinder")
      local steer = require("steering")
      local best, bd = nil, math.huge
      for dy = -1, 1 do
        for dx = -1, 1 do
          local x, y = rmx + dx, rmy + dy
          if (dx ~= 0 or dy ~= 0) and drive(x, y) then
            local cost = cpf.dijkstra_lookup_by_kind(cpf.KIND_NORMAL, x, y, 0)
            if cost and cost < 1e29 and steer.rescue_line_clear(world, rmx, rmy, x, y) then
              local d = cost + ((dx ~= 0 and dy ~= 0) and 0.5 or 0)
              if d < bd then best, bd = { x, y }, d end
            end
          end
        end
      end
      if best then
        smx, smy = best[1], best[2]
        nwx, nwy = U.m2w(smx), U.m2w(smy)
        stand = true
      end
    end
  end
  state._rescue_tgt = { tick = now, mx0 = info.man_x, my0 = info.man_y, smx = smx, smy = smy,
                        nwx = nwx, nwy = nwy, rmx = rmx, rmy = rmy }
  if (moved or stand) and BRAIN_DEBUG_MODE then
    local k = string.format("%d,%d|%d,%d|%d,%d", bit.rshift(info.man_x, 8), bit.rshift(info.man_y, 8),
                            rmx, rmy, smx, smy)
    if state._rescue_tgt_log ~= k then
      state._rescue_tgt_log = k
      print2(string.format("RESCUE_REAL_SQ t=%d rep=(%d,%d) wpos=(%d,%d) real=(%d,%d) stand=(%d,%d) nav=(%d,%d)",
        now, bit.rshift(info.man_x, 8), bit.rshift(info.man_y, 8), info.man_x, info.man_y,
        rmx, rmy, smx, smy, nwx, nwy))
    end
  end
  return smx, smy, nwx, nwy, rmx, rmy
end

-- The rescue fail hold: after LGM_RESCUE_FAIL_HOLD_N PF_FAIL_BLOCKs in a
-- row on a rescue_lgm goal, no rescue_lgm for LGM_RESCUE_FAIL_HOLD_TICKS
-- brain ticks, so the other goals (refuel and the rest) can run. A rescue
-- path found (steering) or the builder back in (or dead) resets the count.
function M.rescue_held(state, now)
  if not C.LGM_RESCUE_REAL_SQUARE then return false end
  local u = state._rescue_hold_until
  return u ~= nil and now < u
end

-- init.lua, at a PF_FAIL_BLOCK.
function M.note_rescue_pf_block(state, goal, now)
  if not (C.LGM_RESCUE_REAL_SQUARE and goal and goal.kind == "rescue_lgm") then return end
  local n = (state._rescue_pf_blocks or 0) + 1
  if n >= (C.LGM_RESCUE_FAIL_HOLD_N or 2) then
    local ht = C.LGM_RESCUE_FAIL_HOLD_TICKS or 250
    state._rescue_hold_until = now + ht
    state._rescue_pf_blocks = 0
    print2(string.format("RESCUE_FAIL_HOLD t=%d dest=(%d,%d) blocks=%d -> no rescue_lgm until t=%d",
      now, goal.mx or -1, goal.my or -1, n, now + ht))
  else
    state._rescue_pf_blocks = n
  end
end

-- A rescue path was found (steering) or the builder is not out walking
-- (init.lua): the fail count starts again. `home`: also end any hold.
function M.note_rescue_ok(state, home)
  state._rescue_pf_blocks = 0
  if home then state._rescue_hold_until = nil end
end

return M
