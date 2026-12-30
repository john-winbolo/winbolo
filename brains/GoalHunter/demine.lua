local bit = require('bitcompat')
-- =========================================================================
-- demine.lua — automatic battle-damage handling: mine clearing + terrain
-- repair (mines take priority when both exist):
--
--   kill_mine      — shoot a known mine off OUR territory (tank's gun).
--                    Push/pop goal interrupt: the tank stops and aims.
--   terrain repair — pave a mine crater / rubble / crater-flood water tile
--                    with a road. NOT a goal: a parallel LGM job
--                    (state._trepair_job), fire-and-forget like farming —
--                    the tank carries on with its current goal while the
--                    LGM walks out and paves. builder.lua dispatches from
--                    the job; this module owns the job lifecycle (paved /
--                    timeout / enemy-near / tank-left-it-behind).
--
-- When a KNOWN mine (TERRAIN_MINE_FLAG set on the brain map) sits within
-- crosshair range of the tank and the current goal is interruptible, PUSH a
-- synthetic kill_mine goal on top of it: the real goal object is stashed
-- UNTOUCHED (substate, timers, scan results, all context) on
-- state._demine_saved. Steering then stops the tank and drives the
-- crosshair — heading AND gunsight length — RIGHT ONTO the mine tile: a
-- shell only detonates a mine when it ENDS on the mined square (shells.c
-- calls minesExpAddItem at both shell-death paths — collision and
-- range-expiry — never mid-flight), exactly like landing a shot on an LGM.
-- The moment the mine flag clears, POP: state.goal = the saved object and
-- the old goal resumes where it left off.
--
-- Interruptible = every goal EXCEPT combat/urgency kinds (kill_lgm,
-- attack_tank, flee/escape/rescue/wait) and any attack_pill substate other
-- than the get-into-position phases (plan_position / approach). The
-- selector holds a pushed kill_mine against replans (init.lua arbitration
-- chain) with flee_to_base as the only preempt.
--
-- Target choice: mines behind the tank cost more, proportionally cheaper
-- the closer the mine's bearing is to the current heading:
--   cost = dist_wu * (1 + DEMINE_BEHIND_MULT * (|heading - bearing| / 128))
-- =========================================================================
local C      = require("constants")
local U      = require("util")
local cpf    = require("cpathfinder")
local viz    = require("viz")
local print2 = require("print2")

local M = {}

-- Goal kinds that must never be interrupted for a mine, and during which a
-- terrain-repair job must not START (combat/urgency — the LGM stays home;
-- an already-running job just keeps going, builder priorities gate it).
local DENY_KINDS = {
  kill_lgm = true, attack_tank = true, kill_mine = true,
  escape_water = true, flee_pill = true, flee_to_base = true,
  rescue_lgm = true, wait_for_lgm = true,
  pill_place = true, place_pill_strategic = true,
}
-- Terrain the repair interrupt paves: mine craters, rubble, and the water
-- a crater floods into. NOT swamp — the opportunistic road-ahead already
-- handles slow terrain on the path; this is damage repair, not paving.
local REPAIR_TT = nil  -- built lazily (constants table indexed by tt)
local function repair_tt()
  if not REPAIR_TT then
    REPAIR_TT = { [C.T_CRATER] = true, [C.T_RUBBLE] = true, [C.T_RIVER] = true }
  end
  return REPAIR_TT
end
-- attack_pill: only the get-into-position phases may be interrupted.
local PILL_OK_SUB = { plan_position = true, approach = true }

-- Shared push/start eligibility (goal-shape only — the mine push adds its
-- own DEMINE_ENABLE + shells gates; the repair job needs neither).
-- for_repair: the terrain-repair job's own question. C.BUILDER_FREE_COMBAT_GOALS
-- (2026-11-04) lets that job start during attack_tank, which only denied it
-- to keep the builder in for the fight; the mine push keeps the full list.
local function eligible(state, info, for_repair)
  if state.command_goal then return false end
  if info.inboat then return false end
  local g = state.goal
  if not g then return false end
  if DENY_KINDS[g.kind]
     and not (for_repair and C.BUILDER_FREE_COMBAT_GOALS
              and g.kind == "attack_tank") then
    return false
  end
  if g.kind == "attack_pill" and not PILL_OK_SUB[g.substate or ""] then
    return false
  end
  return true
end

-- True when a teammate's builder stands within C.DEMINE_ALLY_LGM_TILES of the
-- mine: the shell and the blast would kill it.
local function ally_lgm_near(state, mx, my)
  local r = C.DEMINE_ALLY_LGM_TILES or 0
  local al = r > 0 and state.perc and state.perc.allied_lgm_positions
  if not al then return false end
  for _, a in ipairs(al) do
    if math.abs(a.mx - mx) <= r and math.abs(a.my - my) <= r then return true end
  end
  return false
end
M._ally_lgm_near = ally_lgm_near   -- tests

-- Who laid each mine we were told of: state._mine_layer[my*256+mx] =
-- { pn = slot, t = tick }. Called for every EVENT_MINE_VISIBLE
-- (world.process_events). The layer is the low 7 bits; 0x7F = not known.
function M.note_mine_laid(state, mx, my, layer)
  if not (mx and my and layer) then return end
  state._mine_layer = state._mine_layer or {}
  state._mine_layer[my * 256 + mx] = { pn = bit.band(layer, 0x7F), t = state.tick or 0 }
end

-- Forget mines that are gone, so that a later enemy mine on the same square
-- is not taken for ours. A new note is kept 100 ticks: the map change that
-- shows the mine can come after it.
local function prune_mine_layers(state, now)
  local ml = state._mine_layer
  if not ml or now - (state._mine_layer_prune or -1e9) < 50 then return end
  state._mine_layer_prune = now
  for k, e in pairs(ml) do
    if now - e.t > 100
       and bit.band(U.traw(k % 256, math.floor(k / 256)), TERRAIN_MINE_FLAG) == 0 then
      ml[k] = nil
    end
  end
end

-- True when this bot or a teammate laid the mine.
local function team_mine(state, info, k)
  if not C.DEMINE_SKIP_TEAM_MINES then return false end
  local e = state._mine_layer and state._mine_layer[k]
  if not e or e.pn > 15 then return false end
  return e.pn == info.player_number
      or bit.band(info.allies or 0, bit.lshift(1, e.pn)) ~= 0
end
M._team_mine, M._prune_mine_layers = team_mine, prune_mine_layers   -- tests

-- Best mine in crosshair range, or nil. Raw-terrain box scan around the
-- tank; runs on the DEMINE_SCAN_PERIOD cadence so the ~800 get_terrain
-- reads amortize to noise.
local function find_target(state, world, info)
  local now = state.tick or 0
  local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  local R      = math.floor((C.GUNSIGHT_MAX or 14) / 2)   -- crosshair reach, tiles
  local min_wu = C.DEMINE_MIN_DIST_WU or 512              -- don't blast our own feet
  local max_wu = R * 256
  local cd     = state._demine_cooldown
  local lgm_out = info.man_status ~= C.LGM_INTANK and info.man_x and info.man_y
  local best_mx, best_my, best_cost
  -- Debug viz collector: every considered mine tile + its verdict, cached on
  -- state for draw_overlay to render every tick (scan runs on a cadence).
  local dbg = BRAIN_DEBUG_MODE and { tick = now, tmx = tmx, tmy = tmy,
                                     range = R, min_wu = min_wu, cands = {} } or nil
  for dy = -R, R do
    for dx = -R, R do
      if dx ~= 0 or dy ~= 0 then
        local mx2, my2 = tmx + dx, tmy + dy
        -- OUR influence only: clearing lanes in friendly territory is worth
        -- shells; a mine in contested/enemy ground is theirs to live with
        -- (and shelling it advertises our position for nothing).
        if U.in_map(mx2, my2)
           and (bit.band(U.traw(mx2, my2), TERRAIN_MINE_FLAG)) ~= 0 then
          local infl = cpf.influence_at(mx2, my2) or 0
          local k = my2 * 256 + mx2
          local wx = bit.bor((bit.lshift(mx2, 8)), 128)
          local wy = bit.bor((bit.lshift(my2, 8)), 128)
          local ddx, ddy = wx - info.tankx, wy - info.tanky
          local dist = math.sqrt(ddx * ddx + ddy * ddy)
          local rej, cost = nil, nil
          if infl <= 0 then rej = "not our ground"
          elseif team_mine(state, info, k) then rej = "team mine"
          elseif cd and cd[k] and cd[k] > now then rej = "cooldown"
          elseif dist < min_wu then rej = "too close"
          elseif dist > max_wu then rej = "out of reach"
          elseif lgm_out and U.wdist(info.man_x, info.man_y, wx, wy) < 512 then
            rej = "our LGM near"
          elseif ally_lgm_near(state, mx2, my2) then
            rej = "ally LGM near"
          else
            local bearing = U.aim_at(info.tankx, info.tanky, wx, wy)
            local adiff   = math.abs(U.adiff(U.gun_angle(info), bearing))
            cost = dist * (1.0 + (C.DEMINE_BEHIND_MULT or 2.0) * (adiff / 128.0))
            if not best_cost or cost < best_cost then
              best_cost, best_mx, best_my = cost, mx2, my2
            end
          end
          if dbg then dbg.cands[#dbg.cands + 1] = { mx = mx2, my = my2, cost = cost, rej = rej } end
        end
      end
    end
  end
  if dbg then dbg.best_mx, dbg.best_my, dbg.best_cost = best_mx, best_my, best_cost; state._demine_viz = dbg end
  if not best_mx then return nil end
  -- Only push for a mine we can actually land a shell on from here.
  -- (Lazy require: steering requires other modules but never demine,
  -- so this cannot cycle.)
  local steer = require("steering")
  local wx = bit.bor((bit.lshift(best_mx, 8)), 128)
  local wy = bit.bor((bit.lshift(best_my, 8)), 128)
  if not steer.shot_path_clear(info, world, wx, wy, best_mx, best_my) then
    -- Blocked line: cool the tile down so the scan doesn't re-pick it
    -- every pass; a later scan from elsewhere may see it clear.
    state._demine_cooldown = state._demine_cooldown or {}
    state._demine_cooldown[best_my * 256 + best_mx] = now + 150
    -- Re-tag the (former) winner as blocked in the viz so the overlay shows
    -- WHY the cheapest mine wasn't chosen.
    if dbg then
      for _, c in ipairs(dbg.cands) do
        if c.mx == best_mx and c.my == best_my then c.rej = "shot blocked"; c.cost = nil end
      end
      dbg.best_mx, dbg.best_my, dbg.best_cost = nil, nil, nil
    end
    return nil
  end
  return best_mx, best_my, best_cost
end

-- ── Terrain repair (mine craters / rubble / crater-flood water) ───────────
-- Parallel LGM job, NOT a goal: state._trepair_job is set here, builder.lua
-- dispatches the LGM to pave the tile with a road while the tank carries on
-- with its goal, and the job retires when the tile is paved (backstops in
-- M.update).

-- A hostile tank nearby makes an LGM walk a gift to the enemy.
local function repair_threatened(state, info)
  local perc = state.perc
  if not (perc and perc.enemy_tanks) then return false end
  local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  local r = C.TREPAIR_ENEMY_RANGE or 10
  for _, et in ipairs(perc.enemy_tanks) do
    local dx, dy = et.mx - tmx, et.my - tmy
    if dx * dx + dy * dy <= r * r then return true end
  end
  return false
end

-- True when (mx, my) is a wall square of the live base-shield plan
-- (state._bss.walls, builder.lua base_shield_sustain).
local function bss_wall_square(state, mx, my)
  local S = state._bss
  if not (S and S.walls) then return false end
  for _, w in ipairs(S.walls) do
    if w.mx == mx and w.my == my then return true end
  end
  return false
end

-- C.TREPAIR_ON_ROUTE: the squares of the route the tank drives on, steps 1
-- to n ahead of the tank, as a set { [my*256+mx] = step }. Step 1 is the
-- nav's next square (state.pf.next_mx / next_my, the square steering drives
-- to, as in capture_keep_builder). Steps 2..n follow it along the traced
-- route (state.pf.path_chain, a flat x, y list from the search's start to
-- its end). A chain traced for another goal is not the route steering
-- drives (the same test as danger.our_track_long), so it adds nothing. No
-- next square: the chain is walked on from the tank's own square. No route
-- at all: the set is empty (only the tank's own square is then allowed).
local function route_ahead(state, info, n)
  local set = {}
  local pf = state.pf
  if not pf or n < 1 then return set end
  local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  local chain = pf.path_chain
  if chain and pf.chain_goal_kind then
    local g = state.goal
    if not g or g.kind ~= pf.chain_goal_kind or g.target_id ~= pf.chain_goal_tid then
      chain = nil
    end
  end
  local nwp = chain and math.floor(#chain / 2) or 0
  local got, from = 0, nil
  local nx, ny = pf.next_mx, pf.next_my
  local fx, fy = tmx, tmy                -- the square the chain walk starts after
  if nx and nx >= 0 and ny and pf.status ~= "failed" and not (nx == tmx and ny == tmy) then
    got = 1
    set[ny * 256 + nx] = 1
    fx, fy = nx, ny
  end
  for i = 1, nwp do
    if chain[2 * i - 1] == fx and chain[2 * i] == fy then from = i; break end
  end
  if from then
    local i = from + 1
    while got < n and i <= nwp do
      local k = chain[2 * i] * 256 + chain[2 * i - 1]
      if not set[k] then
        got = got + 1
        set[k] = got
      end
      i = i + 1
    end
  end
  return set
end
M._route_ahead = route_ahead   -- tests

-- Nearest repairable tile within TREPAIR_RADIUS, or nil.
local function find_repair_target(state, world, info)
  local now = state.tick or 0
  if info.man_status ~= C.LGM_INTANK then return nil end
  if repair_threatened(state, info) then return nil end
  local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  local R  = C.TREPAIR_RADIUS or 5
  local cd = state._trepair_cooldown
  local rt = repair_tt()
  local best_mx, best_my, best_d2, best_cost
  -- C.TREPAIR_ON_ROUTE: only the tank's own square (route step 0) and route
  -- steps 1..TREPAIR_ON_ROUTE_AHEAD may be paved. The route is read once,
  -- when the first tile passes every other check. old_* is the tile the old
  -- rule would have picked, for the log line.
  local on_route = C.TREPAIR_ON_ROUTE
  local route = nil
  local old_mx, old_my, old_d2
  local dbg = BRAIN_DEBUG_MODE and { tick = now, tmx = tmx, tmy = tmy,
                                     range = R, cands = {} } or nil
  for dy = -R, R do
    for dx = -R, R do
      local mx2, my2 = tmx + dx, tmy + dy
      if U.in_map(mx2, my2) then
        local tt = U.ttype(mx2, my2)
        if rt[tt] and C.ROAD_BUILD_TERRAIN[tt] then
          local infl = cpf.influence_at(mx2, my2) or 0
          local k = my2 * 256 + mx2
          local d2 = dx * dx + dy * dy
          local cost = C.ROAD_BUILD_TERRAIN[tt]
          local rej = nil
          -- Water: only bridge tiles touching land (a crater flooded at the
          -- shore), never open water in the middle of a river run.
          local ok = true
          if tt == C.T_RIVER then
            ok = false
            if U.in_map(mx2 - 1, my2) and not U.is_water(U.ttype(mx2 - 1, my2)) then ok = true end
            if not ok and U.in_map(mx2 + 1, my2) and not U.is_water(U.ttype(mx2 + 1, my2)) then ok = true end
            if not ok and U.in_map(mx2, my2 - 1) and not U.is_water(U.ttype(mx2, my2 - 1)) then ok = true end
            if not ok and U.in_map(mx2, my2 + 1) and not U.is_water(U.ttype(mx2, my2 + 1)) then ok = true end
            -- Shallow water touching DEEP sea in ANY of its 8 neighbours
            -- is coastline (or a deliberate moat), not a flooded mine
            -- crater — craters flood at inland river/land seams, never
            -- on the deep-sea edge. Leave the shoreline unpaved.
            if ok then
              for ny = my2 - 1, my2 + 1 do
                for nx = mx2 - 1, mx2 + 1 do
                  if (nx ~= mx2 or ny ~= my2) and U.in_map(nx, ny)
                     and U.ttype(nx, ny) == C.T_DEEPSEA then
                    ok = false
                  end
                end
              end
            end
          end
          if infl <= 0 then rej = "not our ground"
          elseif cd and cd[k] and cd[k] > now then rej = "cooldown"
          elseif not ok then rej = "open water"
          -- The engine paves the tank's own square (lgmCheckNewRequest
          -- refuses only a river square with the tank on a boat on it), so
          -- with C.TREPAIR_ON_ROUTE on only that case is refused here.
          -- Off: the old rule, the tank's square is never paved.
          elseif mx2 == tmx and my2 == tmy
                 and (not on_route or (info.inboat and tt == C.T_RIVER)) then rej = "under tank"
          -- C.BASE_SHIELD_V2_SCHED: a base-shield wall square is the
          -- loop's. The builder builds the wall on the rubble or crater
          -- itself; a road there first is a wasted trip.
          elseif C.BASE_SHIELD_V2_SCHED and bss_wall_square(state, mx2, my2) then rej = "shield wall square"
          -- Dynamic reserve (lazy require; builder never requires demine, so
          -- no cycle): terrain repair is a luxury road too — don't pave with
          -- trees an imminent pill place/repair needs.
          elseif (info.trees or 0) < cost + require("builder").road_tree_reserve(state, world, info) then rej = "low trees"
          else
            -- C.TREPAIR_ON_ROUTE (g06 hvm1211 bot2 t=7278): a tile the tank
            -- will not drive over sends the builder out for nothing, maybe
            -- under pill fire. Only the tank's square or route steps 1..N.
            if on_route then
              if not old_d2 or d2 < old_d2 then old_d2, old_mx, old_my = d2, mx2, my2 end
              if not (mx2 == tmx and my2 == tmy) then
                route = route or route_ahead(state, info, C.TREPAIR_ON_ROUTE_AHEAD or 3)
                if not route[k] then rej = "off route" end
              end
            end
            if not rej and (not best_d2 or d2 < best_d2) then
              best_d2, best_mx, best_my, best_cost = d2, mx2, my2, cost
            end
          end
          if dbg then dbg.cands[#dbg.cands + 1] = { mx = mx2, my = my2, tt = tt, cost = cost, rej = rej } end
        end
      end
    end
  end
  -- C.TREPAIR_ON_ROUTE log: the tile the old rule would have picked was
  -- refused for being off the route. One line per tile, then at most one
  -- every TREPAIR_OFF_ROUTE_LOG_TICKS for the same tile.
  if old_mx and not (old_mx == best_mx and old_my == best_my) then
    local lk = old_my * 256 + old_mx
    local L = state._trepair_off_route_log
    if not L or L.k ~= lk or now - L.t >= (C.TREPAIR_OFF_ROUTE_LOG_TICKS or 100) then
      state._trepair_off_route_log = { k = lk, t = now }
      local pf = state.pf
      local g = state.goal
      print2(string.format("TREPAIR_OFF_ROUTE t=%d tile@(%d,%d) tank=(%d,%d) next=(%s,%s) during %s -> %s",
        now, old_mx, old_my, tmx, tmy,
        tostring(pf and pf.next_mx), tostring(pf and pf.next_my),
        tostring(g and g.kind),
        best_mx and string.format("route tile@(%d,%d)", best_mx, best_my) or "no repair"))
    end
  end
  if dbg then dbg.best_mx, dbg.best_my = best_mx, best_my; state._trepair_viz = dbg end
  if not best_mx then return nil end
  -- The LGM must be able to walk there (bless the dest — the target tile
  -- itself is the unwalkable thing we're fixing) and the walk must be safe.
  local reach = cpf_lgm_travel_ticks_map(tmx, tmy, best_mx, best_my, best_mx, best_my, 2000, 150) ~= -1
  -- BUILDER_SEND_CERTAIN_DEATH_ONLY: the danger sample is a fire check, so it
  -- is off; builder.decide's trepair send asks danger.lgm_certain_death.
  local safe  = reach and (C.BUILDER_SEND_CERTAIN_DEATH_ONLY
                           or require("danger").lgm_path_safe_enhanced(info, best_mx, best_my,
                                                     C.LGM_DANGER_LOW, now, world))
  if not (reach and safe) then
    state._trepair_cooldown = state._trepair_cooldown or {}
    state._trepair_cooldown[best_my * 256 + best_mx] = now + 300
    if dbg then
      for _, c in ipairs(dbg.cands) do
        if c.mx == best_mx and c.my == best_my then
          c.rej = reach and "unsafe LGM walk" or "LGM unreachable"
        end
      end
      dbg.best_mx, dbg.best_my = nil, nil
    end
    return nil
  end
  return best_mx, best_my, best_cost
end

-- Per-tick update. Call AFTER goal selection (init.lua think loop):
-- retires a finished/stale terrain-repair job, pops a finished/stale
-- kill_mine back to the saved goal, or — when a shootable mine / repairable
-- tile exists over an interruptible goal — pushes a kill_mine goal (mines
-- first) or starts a parallel repair job.
M._find_repair_target = find_repair_target   -- tests

function M.update(state, world, info)
  local now = state.tick or 0
  local g = state.goal
  prune_mine_layers(state, now)

  -- ── Parallel terrain-repair job lifecycle (independent of the goal) ──
  -- The job is fire-and-forget: builder.lua dispatches the LGM from it
  -- while the tank carries on. Here we just retire it — paved, timed out,
  -- an enemy tank got close, or the tank drove off while the LGM never
  -- managed to start (unsafe walk / no trees / builder never had a slot).
  local job = state._trepair_job
  if job then
    local paved      = not repair_tt()[U.ttype(job.mx, job.my)]
    local timeout    = (now - (job.start or now)) > (C.TREPAIR_MAX_TICKS or 400)
    local threatened = repair_threatened(state, info)
    local left_behind = info.man_status == C.LGM_INTANK
      and U.rdist(bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8), job.mx, job.my)
          > (C.TREPAIR_ABANDON_DIST or 6)
    if paved or timeout or threatened or left_behind then
      if not paved then
        state._trepair_cooldown = state._trepair_cooldown or {}
        state._trepair_cooldown[job.my * 256 + job.mx] = now + 500
      end
      state._trepair_job = nil
      print2(string.format("TREPAIR_DONE t=%d tile@(%d,%d) %s age=%d",
        now, job.mx, job.my,
        paved and "PAVED" or (threatened and "enemy-near"
          or (left_behind and "left-behind" or "timeout")),
        now - (job.start or now)))
    end
  end

  -- ── Active kill_mine: pop when cleared / stale / dry ──────────────
  if g and g.kind == "kill_mine" then
    local cleared = (bit.band(U.traw(g.mx, g.my), TERRAIN_MINE_FLAG)) == 0
    local timeout = (now - (g._push_tick or now)) > (C.DEMINE_MAX_TICKS or 150)
    local dry     = (info.shells or 0) <= 0
    -- A teammate's builder walked up to the mine: hold the shot, look again
    -- in 1 s.
    local ally    = not cleared and ally_lgm_near(state, g.mx, g.my)
    if cleared or timeout or dry or ally then
      if not cleared then
        -- Give up on this tile for a while (blocked geometry / out of
        -- shells) so we don't immediately re-push the same mine.
        state._demine_cooldown = state._demine_cooldown or {}
        state._demine_cooldown[g.my * 256 + g.mx] = now + ((ally and not timeout and not dry) and 50 or 500)
      end
      local saved = state._demine_saved
      state._demine_saved = nil
      state.goal = saved or { kind = "none", mx = 0, my = 0, wx = 0, wy = 0 }
      state.pf.status = "idle"   -- resume with a fresh path step
      print2(string.format("DEMINE_POP t=%d mine@(%d,%d) %s -> resume %s%s",
        now, g.mx, g.my,
        cleared and "CLEARED" or (dry and "out-of-shells" or (timeout and "timeout" or "ally LGM near")),
        state.goal.kind,
        state.goal.substate and ("/" .. tostring(state.goal.substate)) or ""))
    end
    return
  end

  -- ── No interrupt active: consider a mine push / repair job start ────
  local mine_ok = eligible(state, info)
  if not (mine_ok or eligible(state, info, true)) then return end
  if (now - (state._demine_scan_tick or -1e9)) < (C.DEMINE_SCAN_PERIOD or 5) then
    return
  end
  state._demine_scan_tick = now
  if mine_ok and C.DEMINE_ENABLE ~= false
     and (info.shells or 0) >= (C.DEMINE_MIN_SHELLS or 3) then
    local mx, my, cost = find_target(state, world, info)
    if mx then
      state._demine_saved = state.goal
      state.goal = { kind = "kill_mine", mx = mx, my = my,
                     wx = bit.bor((bit.lshift(mx, 8)), 128), wy = bit.bor((bit.lshift(my, 8)), 128),
                     _push_tick = now }
      print2(string.format("DEMINE_PUSH t=%d mine@(%d,%d) cost=%.0f over %s%s shells=%d",
        now, mx, my, cost or -1, state._demine_saved.kind,
        state._demine_saved.substate and ("/" .. tostring(state._demine_saved.substate)) or "",
        info.shells or 0))
      return
    end
  end

  -- No mine to shoot: consider a parallel repair job for battle damage
  -- (crater/rubble/flood water). NOT a goal — the tank carries on with
  -- what it's doing; builder.lua dispatches the LGM from the job.
  -- capture_base is a RACE: no tile repairs while driving to take a base
  -- (the LGM dispatch paces the tank down and delays the grab).
  if C.TREPAIR_ENABLE == false or state._trepair_job then return end
  if state.goal and state.goal.kind == "capture_base" then return end
  local rx, ry, rcost = find_repair_target(state, world, info)
  if not rx then return end
  state._trepair_job = { mx = rx, my = ry, start = now, tree_cost = rcost }
  print2(string.format("TREPAIR_JOB t=%d tile@(%d,%d) tt=%d cost=%d during %s%s trees=%d",
    now, rx, ry, U.ttype_peek(rx, ry), rcost or -1, g.kind,
    g.substate and ("/" .. tostring(g.substate)) or "",
    info.trees or 0))
end

-- =========================================================================
-- Debug overlays. Call every tick from init.lua (BRAIN_DEBUG_MODE only).
-- Renders the cached scan data (find_target / find_repair_target stash it on
-- the scan cadence) so what you see is exactly what the scorer decided.
--   demine_scan  — mine clear: crosshair range ring, each considered mine
--                  (green=chosen, yellow=candidate+cost, red=rejected+reason),
--                  min-dist "no-blast" ring, live shot info on the active kill.
--   trepair_scan — terrain repair: LGM radius ring, each crater/rubble/water
--                  tile (green=chosen, yellow=valid, red=rejected+reason),
--                  the active repair target + LGM link.
-- =========================================================================
function M.draw_overlay(state, world, info)
  if not BRAIN_DEBUG_MODE then return end
  local now = state.tick or 0

  -- ── Mine clear ─────────────────────────────────────────────────────
  if viz.is_on("demine_scan") then
    local v = state._demine_viz
    if v and (now - (v.tick or 0)) <= (C.DEMINE_SCAN_PERIOD or 5) + 2 then
      local tcx, tcy = v.tmx + 0.5, v.tmy + 0.5
      -- Crosshair-reach ring (max) + min-blast ring.
      viz.circle("demine_scan", tcx, tcy, v.range, 120, 200, 255, 60, false, false)
      viz.circle("demine_scan", tcx, tcy, (v.min_wu or 512) / 256.0, 255, 120, 120, 80, false, false)
      for _, c in ipairs(v.cands or {}) do
        local win = v.best_mx and c.mx == v.best_mx and c.my == v.best_my
        local r, g, b = 230, 70, 70                         -- red = rejected
        if win then r, g, b = 60, 230, 60                   -- green = chosen
        elseif c.cost then r, g, b = 235, 220, 70 end       -- yellow = candidate
        viz.rect("demine_scan", c.mx, c.my, c.mx + 1, c.my + 1, r, g, b, win and 180 or 100, true)
        local lbl = c.rej or (c.cost and string.format("%.0f", c.cost)) or "?"
        viz.text("demine_scan", c.mx + 0.5, c.my + 0.5, lbl, "center", 255, 255, 255, 220, 0.4)
      end
    end
    -- Active kill_mine: target ring + live gunsight/land info.
    local g = state.goal
    if g and g.kind == "kill_mine" then
      local mcx, mcy = g.mx + 0.5, g.my + 0.5
      viz.circle("demine_scan", mcx, mcy, 0.55, 255, 60, 60, 255, false, false)
      viz.line("demine_scan", info.tankx / 256.0, info.tanky / 256.0, mcx, mcy, 255, 90, 90, 200)
      local dist = U.wdist(info.tankx, info.tanky, g.wx, g.wy)
      viz.text("demine_scan", mcx, mcy - 0.75,
        string.format("KILL MINE d=%.1ft sl=%d age=%d", dist / 256.0,
                      info.gunrange or 0, now - (g._push_tick or now)),
        "center", 255, 120, 120, 255)
    end
  end

  -- ── Terrain repair ─────────────────────────────────────────────────
  if viz.is_on("trepair_scan") then
    local v = state._trepair_viz
    if v and (now - (v.tick or 0)) <= (C.DEMINE_SCAN_PERIOD or 5) + 2 then
      viz.circle("trepair_scan", v.tmx + 0.5, v.tmy + 0.5, v.range, 120, 255, 160, 60, false, false)
      for _, c in ipairs(v.cands or {}) do
        local win = v.best_mx and c.mx == v.best_mx and c.my == v.best_my
        local r, g, b = 230, 70, 70
        if win then r, g, b = 60, 230, 60
        elseif not c.rej then r, g, b = 235, 220, 70 end
        viz.rect("trepair_scan", c.mx, c.my, c.mx + 1, c.my + 1, r, g, b, win and 170 or 95, true)
        local lbl = c.rej or string.format("road c=%d", c.cost or 0)
        viz.text("trepair_scan", c.mx + 0.5, c.my + 0.5, lbl, "center", 255, 255, 255, 210, 0.4)
      end
    end
    local j = state._trepair_job
    if j then
      local rcx, rcy = j.mx + 0.5, j.my + 0.5
      viz.circle("trepair_scan", rcx, rcy, 0.55, 60, 230, 120, 255, false, false)
      viz.line("trepair_scan", info.tankx / 256.0, info.tanky / 256.0, rcx, rcy, 80, 230, 120, 200)
      -- LGM link if it's out working.
      if info.man_status ~= C.LGM_INTANK and info.man_x then
        viz.line("trepair_scan", info.man_x / 256.0, info.man_y / 256.0, rcx, rcy, 120, 255, 160, 220)
      end
      viz.text("trepair_scan", rcx, rcy - 0.75,
        string.format("REPAIR tt=%d cost=%d age=%d", U.ttype_peek(j.mx, j.my),
                      j.tree_cost or 0, now - (j.start or now)),
        "center", 120, 255, 160, 255)
    end
  end
end

return M
