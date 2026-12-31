local bit = require('bitcompat')
-- =========================================================================
-- cpathfinder.lua -- C-accelerated pathfinding module
--
-- Wraps the C pathfinder engine for use by Lua brains. Each brain
-- instance gets its own isolated pathfinder with its own terrain map,
-- danger grid, and configuration.
--
-- QUICK START:
--   local cpf = require("cpathfinder")
--   cpf.configure()                    -- load defaults
--   cpf.clear_danger()                 -- reset danger grid
--   cpf.stamp_pill(px, py, 9, 15, 0.5) -- stamp hostile pill
--   local status, nx, ny = cpf.path_to(...)  -- find next waypoint
--   local cost = cpf.estimate_cost(...)      -- score a destination
--
-- CUSTOMIZATION:
--   Modders can change any terrain cost, speed, or config value.
--   Custom spatial costs go in the overlay grid.
--
-- CONFIGURABLE VALUES:
--   terrain_cost   - table of terrain_type -> movement cost
--   terrain_speed  - table of terrain_type -> max tank speed
--                    (used to scale danger: slow terrain = more exposure)
--   turn_cost      - cost per 45deg direction change in A* (default 2)
--   wall_shoot_cost - A* cost to path through a wall (default 30)
--   wall_shoot_shells - shells consumed per wall (default 5)
--   shell_reserve  - don't plan wall-shoot below this (default 10)
--   road_build_cost - A* cost for tile we plan to pave (default 12)
--   tree_reserve   - don't plan road-build below this (default 4)
--   mine_penalty   - extra cost for mined tiles (default 40)
--   estimate_samples - sample points for estimate_cost (default 60)
--   water_drain_rate - shells+mines lost per river tile on foot (default 6)
--   shell_loss_cost  - A* cost per shell lost to water drain (default 3)
--   mine_loss_cost   - A* cost per mine lost to water drain (default 2)
--   armour_drain_rate- armour lost per unit of danger-exposure (default 0.02)
--   min_shells       - prune paths arriving with fewer shells (default 0)
--   min_mines        - prune paths arriving with fewer mines (default 0)
--   min_armour       - prune paths arriving with less armour (default 0)
-- =========================================================================

local C = require("constants")
local print2 = require("print2")

local M = {}

-- Default terrain costs (matching constants.lua TERRAIN_COST_LAND)
local DEFAULT_TERRAIN_COST = {
  [C.T_BUILDING]  = 9999,
  [C.T_RIVER]     = 8,
  [C.T_SWAMP]     = 8,
  [C.T_CRATER]    = 8,
  [C.T_ROAD]      = 1,
  [C.T_FOREST]    = 3,
  [C.T_RUBBLE]    = 8,
  [C.T_GRASS]     = 2,
  [C.T_HALFBUILD] = 9999,
  [C.T_BOAT]      = 2,
  [C.T_DEEPSEA]   = 9999,
  [C.T_REFBASE]   = 1,
  [C.T_PILLBOX]   = 2,
  [C.T_UNKNOWN]   = 3,
}

-- Default terrain speeds (matching constants.lua TERRAIN_SPEED)
local DEFAULT_TERRAIN_SPEED = {
  [C.T_BUILDING]  = 0,
  [C.T_RIVER]     = 3,
  [C.T_SWAMP]     = 3,
  [C.T_CRATER]    = 3,
  [C.T_ROAD]      = 16,
  [C.T_FOREST]    = 6,
  [C.T_RUBBLE]    = 3,
  [C.T_GRASS]     = 12,
  [C.T_HALFBUILD] = 0,
  [C.T_BOAT]      = 16,
  [C.T_DEEPSEA]   = 3,
  [C.T_REFBASE]   = 16,
  [C.T_PILLBOX]   = 16,
}

-- Default boat-mode terrain costs (matching constants.lua TERRAIN_COST_BOAT)
local DEFAULT_TERRAIN_COST_BOAT = {
  [C.T_BUILDING]  = 9999,
  [C.T_RIVER]     = 2.5,  -- afloat: between grass (2) and forest (3)
  [C.T_SWAMP]     = 8,
  [C.T_CRATER]    = 8,
  [C.T_ROAD]      = 1,
  [C.T_FOREST]    = 3,
  [C.T_RUBBLE]    = 8,
  [C.T_GRASS]     = 2,
  [C.T_HALFBUILD] = 9999,
  [C.T_BOAT]      = 2.5,  -- boat transition tile (matches afloat)
  [C.T_DEEPSEA]   = 2.5,  -- afloat: between grass (2) and forest (3)
  [C.T_REFBASE]   = 1,
  [C.T_PILLBOX]   = 1,
}

-- Default config scalars
local DEFAULT_CONFIG = {
  turn_cost         = 2,
  wall_shoot_cost   = 30,
  wall_shoot_shells = 5,
  shell_reserve     = 0,    -- let tank use all shells to break walls
  road_build_cost   = 12,
  tree_reserve      = 4,
  mine_penalty      = 300,   -- a visible mine does ~10 armour/hit (4 = dead), so
                             -- route STRONGLY around it; 40 was too weak and the
                             -- Dijkstra happily cut mined-land corners as shortcuts.

  estimate_samples  = 60,
  water_drain_rate  = 6,
  shell_loss_cost   = 3,
  mine_loss_cost    = 2,
  armour_drain_rate = 0.02,
  min_shells        = 0,
  min_mines         = 0,
  min_armour        = 0,
}

-- The tables configure() sends. live_physics.lua scales these for live
-- rules and re-sends only the entries that change.
M.DEFAULTS = {
  terrain_cost  = DEFAULT_TERRAIN_COST,
  terrain_speed = DEFAULT_TERRAIN_SPEED,
}

--- Configure the C pathfinder with defaults, optionally overridden.
--- @param opts table|nil Optional overrides:
---   opts.terrain_cost       = { [type] = cost, ... }  -- sparse overrides
---   opts.terrain_cost_boat  = { [type] = cost, ... }  -- sparse overrides
---   opts.terrain_speed      = { [type] = speed, ... } -- sparse overrides
---   opts.<config_key>       = value                   -- any config scalar
function M.configure(opts)
  opts = opts or {}

  -- Terrain costs
  local tc = opts.terrain_cost or {}
  for type, cost in pairs(DEFAULT_TERRAIN_COST) do
    cpf_set_terrain_cost(type, tc[type] or cost)
  end
  -- Apply any extra types from opts not in defaults
  for type, cost in pairs(tc) do
    if DEFAULT_TERRAIN_COST[type] == nil then
      cpf_set_terrain_cost(type, cost)
    end
  end

  -- Boat costs
  local btc = opts.terrain_cost_boat or {}
  for type, cost in pairs(DEFAULT_TERRAIN_COST_BOAT) do
    cpf_set_boat_cost(type, btc[type] or cost)
  end
  for type, cost in pairs(btc) do
    if DEFAULT_TERRAIN_COST_BOAT[type] == nil then
      cpf_set_boat_cost(type, cost)
    end
  end

  -- Terrain speeds
  local ts = opts.terrain_speed or {}
  for type, speed in pairs(DEFAULT_TERRAIN_SPEED) do
    cpf_set_terrain_speed(type, ts[type] or speed)
  end
  for type, speed in pairs(ts) do
    if DEFAULT_TERRAIN_SPEED[type] == nil then
      cpf_set_terrain_speed(type, speed)
    end
  end

  -- Config scalars
  for key, default in pairs(DEFAULT_CONFIG) do
    cpf_set_config(key, opts[key] or default)
  end

  -- On-foot deep-sea rule in the Dijkstra next-step fallbacks
  -- (C.PF_NEXTSTEP_FOOT_SEA_RULE; PRESETS.keel = false). Set here, not in
  -- DEFAULT_CONFIG, because that loop reads `opts[key] or default` and so
  -- cannot carry an explicit false. The C side takes a float: 0 = off.
  local foot_sea = opts.nextstep_foot_sea_rule
  if foot_sea == nil then foot_sea = C.PF_NEXTSTEP_FOOT_SEA_RULE end
  cpf_set_config("nextstep_foot_sea_rule", foot_sea and 1 or 0)

  -- Chain-rank next-step fallbacks (C.PF_NEXTSTEP_CHAIN_VEER; PRESETS.keel =
  -- false): veer / drift steps follow the traced chain toward the destination
  -- instead of the lowest g (toward the slate root). Same explicit-false
  -- handling as the rule above. An engine without the key ignores it.
  local chain_veer = opts.nextstep_chain_veer
  if chain_veer == nil then chain_veer = C.PF_NEXTSTEP_CHAIN_VEER end
  cpf_set_config("nextstep_chain_veer", chain_veer and 1 or 0)

  -- Slate root heading (C.PF_START_HEADING; PRESETS.keel = false): the root's
  -- first steps pay the turn cost from the tank heading passed to
  -- dijkstra_start. Same explicit-false handling as the rules above. An
  -- engine without the key ignores it, and with the key off the C side drops
  -- the heading, so the old results are kept.
  local start_heading = opts.start_heading
  if start_heading == nil then start_heading = C.PF_START_HEADING end
  cpf_set_config("start_heading", start_heading and 1 or 0)
end

-- Last veto sequence number seen from the C pathfinder, so the debug print
-- below fires once per NEW veto instead of every tick after the first one.
-- Debug bookkeeping only: nothing reads it to make a decision.
local _sea_veto_seq = 0

-- Print the PF_SEA_VETO line if the C next-step call we just made rejected a
-- tile under the on-foot deep-sea rule. Cheap (one C call, six integers) and
-- only made when the brain is recording.
local function _report_sea_veto()
  if not BRAIN_DEBUG_MODE then return end
  local seq, fx, fy, rx, ry, px, py = cpf_sea_veto()
  if seq == _sea_veto_seq then return end
  _sea_veto_seq = seq
  print2(string.format(
    "PF_SEA_VETO t=%d from=(%d,%d) rejected=(%d,%d) picked=(%d,%d)",
    _G._BRAIN_TICK or 0, fx, fy, rx, ry, px, py))
end

-- Thin wrappers over cpf_* globals

function M.set_terrain_cost(type, cost)
  cpf_set_terrain_cost(type, cost)
end

function M.set_terrain_speed(type, speed)
  cpf_set_terrain_speed(type, speed)
end

function M.set_config(key, value)
  cpf_set_config(key, value)
end

function M.clear_danger()
  cpf_clear_danger()
end

function M.stamp_pill(cx, cy, radius, base_danger, anger)
  cpf_stamp_pill(cx, cy, radius, base_danger, anger)
end

function M.set_danger(x, y, value)
  cpf_set_danger(x, y, value)
end

--- Batch-load the danger grid from a Lua table keyed by mkey (my*256 + mx).
--- Clears the grid first, then writes every entry in a single C call —
--- replaces a per-tile Lua->C loop when the whole grid is refreshed.
function M.load_danger(tbl)
  cpf_load_danger(tbl)
end

function M.load_pill_danger_from_threat()
  cpf_load_pill_danger_from_threat()
end

function M.danger_at(x, y)
  return cpf_danger_at(x, y)
end

function M.clear_influence()
  cpf_clear_influence()
end

function M.stamp_influence(cx, cy, radius, strength)
  cpf_stamp_influence(cx, cy, radius, strength)
end

function M.influence_at(x, y)
  return cpf_influence_at(x, y)
end

--- Influence tail (see brainPathfinderRebuildInfluenceTail). Rebuild reads the
--- stamped grid, so call it after the stamps and before merge; merge every tick.
--- deep_margin (optional, 0 = off) keeps the tail off tiles within that many
--- king-moves of deep sea or the map edge.
--- enemy_tail (boolean, optional) picks which sides grow. Only `false` turns
--- the hostile pass off (nil keeps the old both-sides behaviour, so a caller
--- that does not pass it is unchanged): the enemy then keeps its raw stamped
--- discs but spreads no further, nothing cancels our tail, and the front line
--- forms at the edge of the enemy's disc instead of midway.
function M.clear_neutral_zones() cpf_clear_neutral_zones() end
function M.stamp_neutral_zone(cx, cy, radius) cpf_stamp_neutral_zone(cx, cy, radius) end
function M.rebuild_influence_tail(seed_min, radius, start, neutral_step, water_step,
                                  deep_margin, enemy_tail)
  cpf_rebuild_influence_tail(seed_min, radius, start, neutral_step, water_step,
                             deep_margin or 0,
                             (enemy_tail == false) and 0 or 1)
end
function M.merge_influence_tail() cpf_merge_influence_tail() end

--- INF_STANDOFF_GRID (Dec 21, REFIT infstand): the standoff influence grid.
--- A second grid, read only for the pill-take standoff point (goals.lua take
--- cost, pilltake_v2.lua / gh_pt2_v2.c rank). Pills AND bases always stamp
--- it, with the main grid's stamps, ghosts and tail rules. Called by think
--- right after the main grid's merge, so it is built only on a think that
--- built the main grid (skip = state._inf_skip: the last build stands).
--- inf_ub (cpf.inf_use_bases): the bases already stamp the main grid, so
--- the reads use the main grid (mirror, no second build). rv: the
--- reposition_vote module (its ghosts, when ghost_live).
function M.standoff_build(state, world, now, inf_ub, skip, ghost_live, rv)
  if C.INF_STANDOFF_GRID ~= true or skip then return end
  if inf_ub then
    cpf_standoff_mirror()
    state._so_sig = nil   -- the own tail is stale once the mirror runs
    return
  end
  local t0 = BRAIN_DEBUG_MODE and clock_us() or 0
  cpf_standoff_clear()
  local stamp = cpf_standoff_stamp
  local sig, nsig = 0, 0
  local br, bs = C.BASE_INFLUENCE_RADIUS, C.BASE_INFLUENCE_STRENGTH
  local pr, ps = C.PILL_INFLUENCE_RADIUS, C.PILL_INFLUENCE_STRENGTH
  for id, b in pairs(world.bases) do
    if b.owner == "friendly" then
      stamp(b.mx, b.my, br, bs); sig = sig + (id * 131 + 1 + b.mx * 7 + b.my * 13)
    elseif b.owner == "hostile" then
      stamp(b.mx, b.my, br, -bs); sig = sig + (id * 131 + 2 + b.mx * 7 + b.my * 13)
    end
  end
  for id, pm in pairs(world.pills) do
    if pm.health > 0 and not pm.in_tank then
      if pm.owner == "friendly" then
        stamp(pm.mx, pm.my, pr, ps); sig = sig + (id * 9173 + 1 + pm.mx * 7 + pm.my * 13)
      elseif pm.owner == "hostile" then
        stamp(pm.mx, pm.my, pr, -ps); sig = sig + (id * 9173 + 2 + pm.mx * 7 + pm.my * 13)
      elseif pm.owner == "neutral" then
        nsig = nsig + (id * 9173 + 3 + pm.mx * 7 + pm.my * 13)
      end
    end
  end
  if ghost_live then nsig = nsig + rv.ghost_stamp(state, now, stamp) end
  local rebuilt = false
  if C.EXPAND_ENABLED then
    local tsig = sig + nsig
    if state._so_sig ~= tsig
       or (now - (state._so_tick or -1e9)) >= (C.EXPAND_REFRESH_TICKS or 250) then
      -- the neutral zones are the main tail's (same neutral pill set)
      cpf_standoff_rebuild_tail(C.EXPAND_SEED_MIN, C.EXPAND_RADIUS, C.EXPAND_START,
                                C.EXPAND_NEUTRAL_STEP, C.EXPAND_WATER_STEP,
                                C.EXPAND_DEEP_MARGIN or 0,
                                (C.INFLUENCE_ENEMY_TAIL == false) and 0 or 1)
      state._so_sig, state._so_tick = tsig, now
      rebuilt = true
    end
    cpf_standoff_merge()
  end
  if BRAIN_DEBUG_MODE then
    print2(string.format("INF_SO_BUILD t=%d tail=%s %.3fms", now, rebuilt and 1 or 0,
      (clock_us() - t0) / 1000))
  end
end

--- The standoff grid at (x, y) (map squares). Falls back to the main grid
--- when the standoff grid is off or not built (or mirrors the main grid).
function M.standoff_influence_at(x, y)
  return cpf_standoff_influence_at(x, y)
end

--- Influence skip (think, before the stamp loop). The influence grid after
--- the merge is a function of: the stamps (owner side, place, radius and
--- strength, in stamp order) and the tail grid. The tail is rebuilt only when
--- the stamped + neutral pill signature changes or EXPAND_REFRESH_TICKS pass.
--- This builds the EXACT list of what the stamp loop and the signatures read
--- (ids, sides, places, the 4 stamp constants, EXPAND_ENABLED), in the same
--- pairs order the stamp loop walks, and compares it with the last list. True
--- = the same list: the same stamps in the same order and the same tail
--- signature, so the grid from the last think is already the grid this think
--- would make. Two buffers in state are swapped, so no table per think.
-- C.INF_BASES_MAX_LIVE_PILLS: bases stamp only while the live friendly +
-- hostile pills (not carried) number this many or fewer (nil = always).
function M.inf_use_bases(world)
  local cap = C.INF_BASES_MAX_LIVE_PILLS
  if not cap then return true, -1 end
  local live = 0
  for _, pm in pairs(world.pills) do
    if pm.health > 0 and not pm.in_tank
       and (pm.owner == "friendly" or pm.owner == "hostile") then
      live = live + 1
    end
  end
  return live <= cap, live
end

function M.inf_stamps_same(state, world)
  local cur = state._inf_keys_b or {}
  local prev = state._inf_keys
  cur[1] = C.BASE_INFLUENCE_RADIUS; cur[2] = C.BASE_INFLUENCE_STRENGTH
  cur[3] = C.PILL_INFLUENCE_RADIUS; cur[4] = C.PILL_INFLUENCE_STRENGTH
  cur[5] = C.EXPAND_ENABLED and 1 or 0
  cur[6] = C.INF_BASES_MAX_LIVE_PILLS or 1e9
  local n = 6
  for id, b in pairs(world.bases) do
    local o = b.owner
    if o == "friendly" or o == "hostile" then
      cur[n + 1] = id; cur[n + 2] = (o == "friendly") and 1 or 2
      cur[n + 3] = b.mx; cur[n + 4] = b.my
      n = n + 4
    end
  end
  for id, pm in pairs(world.pills) do
    if pm.health > 0 and not pm.in_tank then
      local o = pm.owner
      local k = (o == "friendly" and 3) or (o == "hostile" and 4) or (o == "neutral" and 5) or nil
      if k then
        cur[n + 1] = id; cur[n + 2] = k; cur[n + 3] = pm.mx; cur[n + 4] = pm.my
        n = n + 4
      end
    end
  end
  for i = #cur, n + 1, -1 do cur[i] = nil end
  local same = prev ~= nil and #prev == n
  if same then
    for i = 1, n do
      if prev[i] ~= cur[i] then same = false; break end
    end
  end
  state._inf_keys, state._inf_keys_b = cur, prev
  return same
end
--- Tail value at (x,y) if the tail won the merge there, else 0 (viz).
function M.influence_tail_at(x, y) return cpf_influence_tail_at(x, y) end
--- After a merge: tail cells (+,-), cells the tail won (+,-), front cells on
--- stamps alone, front cells on the merged grid, cells at the -1 tie value.
function M.influence_tail_stats() return cpf_influence_tail_stats() end

function M.set_overlay(x, y, value)
  cpf_set_overlay(x, y, value)
end

function M.clear_overlay()
  cpf_clear_overlay()
end

--- Set a per-tile danger offset applied on-the-fly during A*.
--- Use negative values to subtract a pill's danger contribution,
--- modelling it as dead without touching the actual danger grid.
--- Must call clear_danger_offset() after the search.
function M.set_danger_offset(x, y, value)
  cpf_set_danger_offset(x, y, value)
end

function M.clear_danger_offset()
  cpf_clear_danger_offset()
end

--- Bulk-load danger offsets from a mkey-keyed table (my*256+mx -> value).
--- Optional scale multiplier (default 1.0); pass -1 to subtract a pill
--- contrib table. Clears first.
function M.load_danger_offset(tbl, scale)
  cpf_load_danger_offset(tbl, scale or 1)
end

--- Run incremental A* toward (dx, dy).
--- @return status integer  0=running, 1=done, -1=failed
--- @return nx integer      next step x (-1 if no step yet)
--- @return ny integer      next step y (-1 if no step yet)
-- Records which method satisfied the last path_to call: "dij" when the
-- Dijkstra slate already covered the destination, "astar" when we had
-- to run a fresh A*. Read by the steering perf-log emit so the timing
-- panel can label "search (dijkstra)" vs "search (A*)".
M._last_method = "dij"

-- Route keep (C.PF_REROUTE_KEEP_MARGIN / C.PF_REROUTE_KEEP_FRAC; PRESETS.keel
-- = 0 and 0, off). The slates are rooted at the tank, and each new slate can
-- pick a different first step from a route of near equal cost, so the tank
-- turned from one to the other (debug session
-- 20261103_165532_1_v3_anchor_helm_s205, player 2, brain ticks 1524-2266).
-- When a NEW slate answers with another first step, the old route is priced
-- again (cpf_dijkstra_keep_check) and the old step is kept when
--   g_keep <= g_new + max(PF_REROUTE_KEEP_MARGIN, PF_REROUTE_KEEP_FRAC * g_new).
-- One check per new slate answer, not per tick.
--
-- The old step is never kept when (reason in the PF_KEEP line):
--   dest      the destination changed            (start over below)
--   boat      the tank boarded or left a boat    (start over below)
--   jump      the tank moved more than one square: respawn (start over below)
--   reroot    init.lua re-rooted the slates (boat change or respawn) and
--             called M.route_keep_reset
--   (none)    the tank is on the old step: a normal advance
--   backup    an older slate answered, because the newest slate has not
--             reached the destination yet (C rc 2)
--   not_next  the old step is not one of the tank's 8 neighbours
--   ally      the old step is in the live obstacle set (an ally tank)
--   overlay   the old step has overlay 32767 (C rc 3)
--   inf       the new slate does not reach the old step (C rc 4)
--   off_route the old step is not on the saved route (C rc 5)
--   limit     the same step was kept for PF_REROUTE_KEEP_MAX_RESTARTS new
--             slates in a row
-- A keep ends when the tank reaches the old step, at the next check, or when
-- the old step stops being a neighbour, an ally moves onto it or its overlay
-- goes to 32767 (reason "drop:<why>").
--
-- The PF_FLIP guard in steering.lua sees the step this returns, as before.
-- Its fresh A* calls path_to with skip_dijkstra, and every A* answer ends the
-- memory here (M.route_keep_reset), so no keep runs across an A* hold.
local _keep = { dx = -1, dy = -1, n = 0, keeping = false }
local KEEP_SKIP = { [1] = "no_answer", [2] = "backup", [3] = "overlay",
                    [4] = "inf", [5] = "off_route" }

function M.route_keep_reset()
  local K = _keep
  K.dx, K.dy, K.ox, K.oy, K.sx, K.sy = -1, -1, nil, nil, nil, nil
  K.boat, K.ia, K.ib, K.ic = nil, nil, nil, nil
  K.keeping, K.n = false, 0
end

-- true when tile (x,y) is in the live obstacle set: a list of packed keys
-- (y*256+x) or a key set, as M.flip_astar in steering.lua reads it.
local function _keep_obstacle(obstacles, x, y)
  if not obstacles then return false end
  local key = y * 256 + x
  for k, v in pairs(obstacles) do
    if ((v == true) and k or v) == key then return true end
  end
  return false
end

-- Follow this answer: save its route and take its step as the old step.
local function _keep_adopt(K, sx, sy, dx, dy, in_boat, nx, ny, ia, ib, ic)
  cpf_dijkstra_route_save()
  K.dx, K.dy, K.sx, K.sy, K.boat = dx, dy, sx, sy, in_boat
  K.ox, K.oy, K.ia, K.ib, K.ic = nx, ny, ia, ib, ic
  K.keeping, K.n = false, 0
end

local function _keep_log(sx, sy, dx, dy, K, nx, ny, g_new, g_keep, margin, what)
  if BRAIN_DEBUG_MODE then print2(string.format(
    "PF_KEEP t=%d tile=(%d,%d) dest=(%d,%d) old=(%d,%d) new=(%d,%d) g_new=%.1f g_keep=%.1f gap=%.1f margin=%.1f -> %s kept=%d",
    _G._BRAIN_TICK or 0, sx, sy, dx, dy, K.ox or -1, K.oy or -1, nx, ny,
    g_new or 0, g_keep or 0, (g_keep or 0) - (g_new or 0), margin or 0,
    what, K.n)) end
end

--- M.route_keep(sx, sy, dx, dy, in_boat, nx, ny, obstacles) -> x, y, what
--- Called by M.path_to right after a Dijkstra next step (nx,ny). Returns the
--- step to take: (nx,ny), or the old step while a keep holds. what (for
--- tests) is nil when no check ran, else "keep", "switch", "skip:<reason>"
--- or "drop:<reason>". With both knobs 0 it returns (nx,ny) and calls nothing.
function M.route_keep(sx, sy, dx, dy, in_boat, nx, ny, obstacles)
  local margin0 = C.PF_REROUTE_KEEP_MARGIN or 0
  local frac = C.PF_REROUTE_KEEP_FRAC or 0
  if margin0 <= 0 and frac <= 0 then return nx, ny end
  if not rawget(_G, "cpf_dijkstra_keep_check") then return nx, ny end
  local K = _keep
  local slate, started, version, fresh = cpf_dijkstra_answer()
  if not slate then
    M.route_keep_reset()
    return nx, ny
  end
  -- Answer identity: slates 0/1 (SHORT) and 2/3 (LONG) copy into each other
  -- with started_tick and version, so a backup copy is the same answer.
  local ia, ib, ic = math.floor(slate / 2), started, version

  -- Start over: no memory, a new destination, a boat change, or a jump.
  if K.ox == nil or K.dx ~= dx or K.dy ~= dy or K.boat ~= in_boat
     or math.abs(sx - K.sx) > 1 or math.abs(sy - K.sy) > 1 then
    _keep_adopt(K, sx, sy, dx, dy, in_boat, nx, ny, ia, ib, ic)
    return nx, ny
  end
  -- Normal advance: the tank is on the old step.
  if sx == K.ox and sy == K.oy then
    _keep_adopt(K, sx, sy, dx, dy, in_boat, nx, ny, ia, ib, ic)
    return nx, ny
  end

  local not_next = math.abs(K.ox - sx) > 1 or math.abs(K.oy - sy) > 1
  if K.ia == ia and K.ib == ib and K.ic == ic then
    -- The same answer as before.
    if K.keeping then
      local why = not_next and "not_next"
               or _keep_obstacle(obstacles, K.ox, K.oy) and "ally"
               or (cpf_get_overlay(K.ox, K.oy) or 0) >= 32767 and "overlay"
               or nil
      if not why then
        K.sx, K.sy = sx, sy
        return K.ox, K.oy, "keep"
      end
      _keep_log(sx, sy, dx, dy, K, nx, ny, nil, nil, nil, "drop:" .. why)
      _keep_adopt(K, sx, sy, dx, dy, in_boat, nx, ny, ia, ib, ic)
      return nx, ny, "drop:" .. why
    end
    -- Follow it. A running slate can change its step as it grows: save the
    -- route again so the old step is on the saved route.
    if nx ~= K.ox or ny ~= K.oy then cpf_dijkstra_route_save() end
    K.sx, K.sy, K.ox, K.oy = sx, sy, nx, ny
    return nx, ny
  end

  -- A new slate answers.
  if nx == K.ox and ny == K.oy then
    _keep_adopt(K, sx, sy, dx, dy, in_boat, nx, ny, ia, ib, ic)
    return nx, ny
  end
  -- It wants another first step: one check.
  local why
  if not fresh then why = "backup"
  elseif not_next then why = "not_next"
  elseif _keep_obstacle(obstacles, K.ox, K.oy) then why = "ally"
  elseif K.keeping and K.n >= (C.PF_REROUTE_KEEP_MAX_RESTARTS or 3) then why = "limit"
  end
  local g_new, g_keep, margin
  if not why then
    local rc
    rc, g_new, g_keep = cpf_dijkstra_keep_check(sx, sy, K.ox, K.oy, dx, dy)
    if rc ~= 0 then why = KEEP_SKIP[rc] or ("rc" .. tostring(rc)) end
  end
  if not why then
    margin = math.max(margin0, frac * g_new)
    if g_keep <= g_new + margin then
      K.keeping, K.n = true, K.n + 1
      _keep_log(sx, sy, dx, dy, K, nx, ny, g_new, g_keep, margin, "keep")
      K.sx, K.sy, K.ia, K.ib, K.ic = sx, sy, ia, ib, ic
      return K.ox, K.oy, "keep"
    end
  end
  local what = why and ("skip:" .. why) or "switch"
  _keep_log(sx, sy, dx, dy, K, nx, ny, g_new, g_keep, margin, what)
  _keep_adopt(K, sx, sy, dx, dy, in_boat, nx, ny, ia, ib, ic)
  return nx, ny, what
end

function M.path_to(sx, sy, dx, dy, in_boat, shells, trees, mines, armour, budget, skip_dijkstra, obstacles, avoid_penalty)
  -- Try Dijkstra first — same cost surface, no duplicate A* search.
  -- Uses KIND_NORMAL (0) for general navigation.
  -- Passes current tank position so it finds the next step from HERE,
  -- not from the Dijkstra source (which may be stale).
  -- skip_dijkstra: set true when the slate is known-stale for the
  -- destination tile (e.g. capture_pill targeting a pill that JUST
  -- died — slate still treats it as alive/impassable). Forces a
  -- fresh A* search every tick instead of trusting the cached slate.
  if C.DIJKSTRA_USE_FOR_GOALS and not skip_dijkstra then
    -- obstacles: optional live tile-key set (y*256+x) the tracer veers around
    -- at trace time (instant ally-tank dodge, no slate recompute).
    -- in_boat is the tank's LIVE boat state, and it is passed because the C
    -- side's on-foot deep-sea rule must not read the slate's SEED state: for a
    -- few ticks after the tank boards, every live slate still says "on foot"
    -- and the rule would refuse to let the boat move onto the water.
    local nx, ny = cpf_dijkstra_next_step(M.KIND_NORMAL, sx, sy, dx, dy,
                                          obstacles, avoid_penalty, in_boat)
    _report_sea_veto()
    if nx then
      nx, ny = M.route_keep(sx, sy, dx, dy, in_boat, nx, ny, obstacles)
      if BRAIN_DEBUG_MODE then
        print2(string.format("nav: dij (%d,%d)->(%d,%d) next=(%d,%d)", sx, sy, dx, dy, nx, ny))
      end
      M._last_method = "dij"
      return 1, nx, ny
    end
    if BRAIN_DEBUG_MODE then
      print2(string.format("nav: dij MISS (%d,%d)->(%d,%d) — falling back to A*", sx, sy, dx, dy))
    end
  end
  -- Fallback to A* if Dijkstra hasn't reached the destination yet. An A*
  -- step is not a slate step, so the route keep starts over after it.
  if _keep.ox then M.route_keep_reset() end
  local status, nx, ny = cpf_path_to(sx, sy, dx, dy, in_boat, shells, trees, mines, armour, budget)
  if BRAIN_DEBUG_MODE then
    print2(string.format("nav: A* (%d,%d)->(%d,%d) status=%d next=(%s,%s)",
      sx, sy, dx, dy, status, tostring(nx), tostring(ny)))
  end
  M._last_method = "astar"
  return status, nx, ny
end

--- One-shot A* cost query. Returns true path cost to (dx,dy).
--- Clobbers the active path_to search state — call before path_to.
--- @return cost number  (COST_INF ~1e30 if unreachable/budget exhausted)
M._cost_to_budget = 16000  -- runtime-adjustable from BrainTest debug panel

function M.cost_to(sx, sy, dx, dy, in_boat, shells, trees, mines, armour, budget)
  return cpf_cost_to(sx, sy, dx, dy, in_boat, shells, trees, mines, armour, budget or M._cost_to_budget)
end

--- Strict A* cost query — bypasses the Dijkstra-first shortcut in
--- smart_cost. Use this when the caller has already decided the slate
--- data is stale and wants A* against the live danger grid. allow_boat
--- mirrors the cost_to_ex flag (1 = explore boat transitions, 0 = land-
--- only, halves the search space).
function M.cost_to_astar(sx, sy, dx, dy, in_boat, shells, trees, mines, armour, budget, allow_boat)
  return cpf_cost_to(sx, sy, dx, dy, in_boat, shells, trees, mines, armour,
                     budget or M._cost_to_budget,
                     allow_boat == nil and 1 or (allow_boat and 1 or 0))
end

--- Reset incremental cost_to state. Call once at start of replan cycle.
function M.cost_to_reset(sx, sy, in_boat, shells, trees, mines, armour)
  cpf_cost_to_reset(sx, sy, in_boat, shells, trees, mines, armour)
end

--- Incremental cost_to: reuses prior search state, returns instantly if
--- target was already reached by a previous call this cycle.
function M.cost_to_incremental(dx, dy, budget)
  return cpf_cost_to_incremental(dx, dy, budget or M._cost_to_budget)
end

--- Full Dijkstra from (sx, sy). No heuristic, no destination, no budget —
--- expands every reachable tile and reports timing. After it returns, the
--- internal g_cost array holds min cost to every reachable node.
--- Returns: us_taken, expanded_nodes, peak_open_size
function M.dijkstra_from(sx, sy, in_boat, shells, trees, mines, armour)
  return cpf_dijkstra_from(sx, sy, in_boat, shells, trees, mines, armour)
end

--- Begin a new incremental Dijkstra search on the given slate.
---   slate: 0 .. DIJKSTRA_NUM_SLATES-1
---   tick:  caller-supplied recency counter (typically state.tick).
---          Newer searches win in lookup_by_kind even when still running.
---   exact: nil/true = exact wall_shoot shell tracking, false = optimistic
---   danger_scale: per-slate danger weighting (1.0 = standard)
---   kind: matcher tag — lookups search slates with the same kind
---   heading: tank direction 0..255 at the root, or nil. The C side uses it
---            only while "start_heading" is on (C.PF_START_HEADING).
function M.dijkstra_start(slate, tick, sx, sy, in_boat, shells, trees, mines, armour,
                          max_cost, exact, danger_scale, kind, allow_boat, heading)
  if exact == nil then exact = true end
  if allow_boat == nil then allow_boat = 1 end
  cpf_dijkstra_start(slate, tick, sx, sy, in_boat, shells, trees, mines, armour,
                     max_cost or 0, exact, danger_scale or 1.0, kind or 0, allow_boat,
                     heading)
end

function M.dijkstra_copy_slate(src, dst)
  cpf_dijkstra_copy_slate(src, dst)
end

--- Resume the slate's Dijkstra. tick lets C record completed_tick when
--- the search finishes this step. Returns: done, expanded, peak_open.
function M.dijkstra_step(slate, tick, budget)
  return cpf_dijkstra_step(slate, tick, budget)
end

--- O(1) raw lookup of one slate.
function M.dijkstra_cost_at(slate, x, y, boat)
  return cpf_dijkstra_cost_at(slate, x, y, boat or 0)
end

-- Obstacle-aware next step (for viz / callers that want the veered route
-- directly). obstacles: flat array of packed tile keys (y*256+x); penalty
-- defaults large. in_boat is the tank's LIVE boat state (0/1) and is optional:
-- pass it from any caller that is actually steering the tank, and leave it out
-- of viz probes and cost sweeps, where the C side falls back to the slate's own
-- seed state. Returns nx, ny or nil.
function M.dijkstra_next_step(kind, sx, sy, dx, dy, obstacles, penalty, in_boat)
  local nx, ny = cpf_dijkstra_next_step(kind, sx, sy, dx, dy, obstacles,
                                        penalty, in_boat)
  _report_sea_veto()
  return nx, ny
end

--- Smart lookup: searches all slates of matching kind in started_tick
--- descending order, returns first finite cost. Newer (running) slates
--- win over older completed ones; partial-result fallback to older
--- slates is automatic when the newer slate hasn't reached the tile yet.
function M.dijkstra_lookup_by_kind(kind, x, y, boat)
  return cpf_dijkstra_lookup_by_kind(kind, x, y, boat or 0)
end

--- Pick the slate index to overwrite next when starting a search of the
--- given kind. Prefers unused slots, then oldest of matching kind, then
--- oldest overall — preserving the freshest matching slate as fallback.
function M.dijkstra_pick_reuse_slate(kind)
  return cpf_dijkstra_pick_reuse_slate(kind)
end

--- Returns the slate index of the freshest matching kind, or -1.
function M.dijkstra_find_best(kind)
  return cpf_dijkstra_find_best(kind)
end

--- Returns: active, done, kind, started_tick, completed_tick,
---          expanded, peak_open, src_x, src_y, in_boat, danger_scale
function M.dijkstra_status(slate)
  return cpf_dijkstra_status(slate)
end

--- Smart cost lookup: try the dijkstra slate of the requested kind
--- first, fall back to a fresh A* cost_to if the slate has no finite
--- cost for the destination yet. Gated by C.DIJKSTRA_USE_FOR_GOALS so
--- the entire fast-path can be turned off for A/B testing.
---
---   kind:    KIND_NORMAL (0) or KIND_PILL (1) — must match the kind
---            the brain's scheduler used when starting the slate.
---   sx, sy:  source (only used by the cost_to fallback; dijkstra
---            ignores this — its source is whatever was passed to
---            dijkstra_start).
---   dx, dy:  destination
---   in_boat, shells, trees, mines, armour: passed to cost_to fallback
function M.smart_cost(kind, sx, sy, dx, dy, in_boat, shells, trees, mines, armour, budget, allow_boat)
  if C.DIJKSTRA_USE_FOR_GOALS then
    local c = cpf_dijkstra_lookup_by_kind(kind, dx, dy, in_boat or 0)
    if c < 1e29 then return c end
  end
  return cpf_cost_to(sx, sy, dx, dy, in_boat, shells, trees, mines, armour,
                     budget or 4000,
                     allow_boat == nil and 1 or (allow_boat and 1 or 0))
end

--- smart_cost split in two: (total, danger_part, src).
--- danger_part is the share of `total` that the pill danger field added
--- along the path (danger * danger_scale * 16/speed per tile, x1.41 on a
--- diagonal step); total - danger_part is the terrain/turn/overlay part.
---   Dijkstra (src "dij"): exact. The slate path is traced, each path tile
---     gets its live danger, and cpf_dijkstra_lookup_subtract_by_kind
---     removes that from the slate cost with the slate's own formula
---     (wall, road-build and diagonal branches included).
---   A* fallback (src "astar"): the traced A* path is walked here with the
---     normal-tile formula (danger_scale 1.0; walls at speed 3).
--- danger_part is clamped to [0, total]. Used by take_cover
--- (C.TAKE_COVER_PATH_DANGER_W). 4th value: the traced path (flat x,y
--- list; nil when none) for take_cover's lethal path test
--- (C.TAKE_COVER_LETHAL_PATH).
function M.smart_cost_split(kind, sx, sy, dx, dy, in_boat, shells, trees, mines, armour)
  local boat = in_boat or 0
  local total, path, src
  if C.DIJKSTRA_USE_FOR_GOALS then
    local c = cpf_dijkstra_lookup_by_kind(kind, dx, dy, boat)
    if c < 1e29 then
      total, src = c, "dij"
      path = cpf_dijkstra_trace_path_by_kind(kind, dx, dy, 2048)
      if not path or #path == 0 then return total, 0, src end
      local tbl = {}
      for i = 1, #path, 2 do
        local x, y = path[i], path[i + 1]
        local d = cpf_danger_at(x, y) or 0
        if d > 0 then tbl[y * 256 + x] = d end
      end
      local rest = cpf_dijkstra_lookup_subtract_by_kind(kind, dx, dy, boat, tbl)
      local dp = total - (rest or total)
      if dp < 0 then dp = 0 elseif dp > total then dp = total end
      return total, dp, src, path
    end
  end
  total = cpf_cost_to(sx, sy, dx, dy, in_boat, shells, trees, mines, armour, 4000, 1)
  if not total or total >= 1e29 then return total, 0, "astar" end
  path = cpf_trace_last_search(dx, dy)
  if not path or #path < 4 then return total, 0, "astar" end
  local ts = C.TERRAIN_SPEED or {}
  local dp = 0
  for i = 3, #path, 2 do
    local x, y = path[i], path[i + 1]
    local d = cpf_danger_at(x, y) or 0
    if d > 0 then
      local tt = bit.band(get_terrain(x, y), 0x0F)
      local spd = (tt == C.T_BUILDING or tt == C.T_HALFBUILD) and 3 or (ts[tt] or 16)
      if spd < 0.1 then spd = 0.1 end
      local diag = (x ~= path[i - 2] and y ~= path[i - 1]) and 1.41 or 1.0
      dp = dp + d * (16 / spd) * diag
    end
  end
  if dp > total then dp = total end
  return total, dp, "astar", path
end

--- Same as smart_cost but NO A* fallback. Returns math.huge when no
--- Dijkstra slate has reached the destination yet. Used by the goal
--- evaluator during the cold-start window: an A* fallback per
--- candidate per tick costs ~7-10 ms and stacks across the warmup
--- interval; better to defer the candidate and let the next
--- build_eval_queue cycle pick it up after Dijkstra completes.
---
--- Truly unreachable tiles (small islands without a boat etc.) keep
--- returning math.huge forever, which is fine — the pool selector
--- treats inf-cost candidates as not selectable.
function M.smart_cost_dij_only(kind, dx, dy, in_boat)
  if not C.DIJKSTRA_USE_FOR_GOALS then return math.huge end
  return cpf_dijkstra_lookup_by_kind(kind, dx, dy, in_boat or 0) or math.huge
end

--- Dijkstra lookup that ALSO subtracts a target pill's per-tile
--- contribution along the realized path. pcontrib_table is the map
--- the brain already builds at threat.pill_contrib[pill_key] (tile_key
--- → penalty). The C side walks the slate's parent chain, scales each
--- non-source tile's contribution by the slate's danger_scale and the
--- per-tile inv_speed (matching the slate's expansion formula), and
--- subtracts the sum from the slate cost. Result is the exact "as-if-
--- target-pill-were-dead" cost — replaces the prior smart_cost +
--- self_dr-walk approximation. Pass pcontrib_table=nil to fall through
--- to plain lookup. No A* fallback (returns math.huge when no slate
--- has the destination).
function M.dijkstra_lookup_subtract_by_kind(kind, dx, dy, in_boat, pcontrib_table)
  if not C.DIJKSTRA_USE_FOR_GOALS then return math.huge end
  return cpf_dijkstra_lookup_subtract_by_kind(kind, dx, dy, in_boat or 0, pcontrib_table) or math.huge
end


-- Convenience constants for the kind parameter.
-- KIND_NORMAL: standard danger-weighted path cost.
-- KIND_PILL:   path cost with a specific pill's local danger contribution
--              subtracted — used when the bot will neutralise that pill
--              en-route, so its fire field shouldn't inflate the cost.
--              Implemented via smart_cost_minus_pill_danger(); the caller
--              supplies the pill's per-tile contrib map from threat.pill_contrib.
M.KIND_NORMAL = 0
M.KIND_PILL   = 1

--- Force a rebuild of the precomputed edge cost grid. Normally happens
--- lazily after the map pointer changes; call this manually after a
--- terrain edit (base capture, pillbox demolition).
function M.rebuild_edge_costs()
  cpf_rebuild_edge_costs()
end

--- Estimate travel cost along a straight line.
--- @return cost number
function M.estimate_cost(sx, sy, dx, dy, in_boat)
  return cpf_estimate_cost(sx, sy, dx, dy, in_boat)
end

--- 8-neighbor cheapest-adjacent sweep. Iterates the 8 tiles around
--- (mx, my), runs smart_cost(kind, sx, sy, ax, ay, ...) for each
--- in-map neighbor, and returns (best_cost, best_x, best_y) for
--- the cheapest. Returns (math.huge, nil, nil) if all neighbors are
--- out of map or unreachable. Centralises a pattern that was
--- duplicated in goals.lua (3 sites) and attack.lua (1 site).
---
--- Kind selects the slate (KIND_NORMAL or KIND_PILL).
local DX8 = { 0, 1, 1, 1, 0, -1, -1, -1 }
local DY8 = { -1, -1, 0, 1, 1, 1, 0, -1 }
function M.cheapest_adjacent(kind, sx, sy, mx, my, in_boat, shells, trees, mines, armour)
  local best_cost = math.huge
  local best_x, best_y = nil, nil
  for d = 1, 8 do
    local ax = mx + DX8[d]
    local ay = my + DY8[d]
    if ax >= 0 and ax <= 255 and ay >= 0 and ay <= 255 then
      local ac = M.smart_cost(kind, sx, sy, ax, ay, in_boat or 0,
                              shells or 32, trees or 0, mines or 0, armour or 40)
      if ac < best_cost then
        best_cost = ac
        best_x, best_y = ax, ay
      end
    end
  end
  return best_cost, best_x, best_y
end

--- Same shape but uses dijkstra_lookup_by_kind (no smart_cost A*
--- fallback). Returns (best_cost, best_x, best_y) where unreachable
--- tiles produce math.huge. Use when you only want the slate's
--- precomputed value and don't want to trigger an A* fallback.
function M.cheapest_adjacent_dij(kind, mx, my, in_boat)
  local best_cost = math.huge
  local best_x, best_y = nil, nil
  for d = 1, 8 do
    local ax = mx + DX8[d]
    local ay = my + DY8[d]
    if ax >= 0 and ax <= 255 and ay >= 0 and ay <= 255 then
      local ac = M.dijkstra_lookup_by_kind(kind, ax, ay, in_boat or 0)
      if ac < best_cost then
        best_cost = ac
        best_x, best_y = ax, ay
      end
    end
  end
  return best_cost, best_x, best_y
end

--- Simulate a shell flight (real physics: SHELL_SPEED, SHELL_START_ADD,
--- 24.8 fixed-point step) from origin world coords toward target world
--- coords. Returns the unique tiles the shell would cross, in order,
--- as a list of { mx = ..., my = ... }.
---
--- shooter_type: M.SHOT_TANK (default) or M.SHOT_PILL.
--- sight_len:    tank sightLen 1..14; 0 (default) = GUNSIGHT_MAX.
---               Ignored for SHOT_PILL (the sim's pill_fire_length).
--- SHOT_PILL aims with the pill's own utilCalcAngle, SHOT_TANK with
--- atan2 (C.SHOT_SIM_ENGINE_EXACT; false = atan2 for both).
function M.simulate_shot(ox, oy, tx, ty, shooter_type, sight_len)
  -- Defensive: cpf_simulate_shot's C binding uses luaL_checkinteger
  -- on the wu coords, which crashes the brain if a float slips
  -- through (e.g. from a sin/cos product). Round half-up to int
  -- here so individual call sites don't have to remember.
  return cpf_simulate_shot(
    math.floor(ox + 0.5), math.floor(oy + 0.5),
    math.floor(tx + 0.5), math.floor(ty + 0.5),
    shooter_type or M.SHOT_TANK,
    sight_len or 0,
    C.SHOT_SIM_ENGINE_EXACT ~= false)
end

--- Bit-exact shell trajectory simulation: pass the firing angle
--- directly (0..255 bradians, FLOAT) instead of inferring from a
--- target point. Use this with info.tank_angle for a bit-exact
--- match to the engine's actual shell flight — the engine stores
--- tank.angle as a float and shellsAddItem fires at that exact
--- value, so the BYTE-floored info.direction misses the actual
--- flight path by up to one brad (~3 game pixels at gun_range 7).
function M.simulate_shot_angle(ox, oy, angle, shooter_type, sight_len)
  return cpf_simulate_shot_angle(
    math.floor(ox + 0.5), math.floor(oy + 0.5),
    angle,                              -- pass float through
    shooter_type or M.SHOT_TANK,
    sight_len or 0,
    C.SHOT_SIM_ENGINE_EXACT ~= false)
end

--- Predict the tank's resting position if it begins braking THIS tick, using
--- the engine-exact decel + residual-move model (C cpf_predict_stop). Returns
--- stop world coords (wx, wy). terrain_cap is the current tile's max speed
--- (C.TERRAIN_SPEED[tile]); omit for uniform-terrain (no over-cap decel).
-- trace (optional): when true, also returns a 3rd value, an array of per-tick
-- {speed, decel, dist, after, resid} for debugging the brake ramp.
-- min_speed (optional): stop the sim once speed drops to/below this rather than
-- running the slow creep tail down to 0. Defaults to PREDICT_STOP_MIN_SPEED.
function M.predict_stop(tankx, tanky, angle, speed, terrain_cap, trace, min_speed)
  local sx, sy = math.floor(tankx + 0.5), math.floor(tanky + 0.5)
  local psx, psy, tr = cpf_predict_stop(
    sx, sy,
    angle,                              -- pass float through
    speed or 0,
    terrain_cap or 255,
    trace and true or false,
    min_speed or C.PREDICT_STOP_MIN_SPEED or 0)
  -- Realism scale: the engine model under-predicts the coast, so stretch the
  -- predicted stop point outward from the start along the predicted travel
  -- vector. Applied centrally so every consumer (approach / in_range / charge /
  -- viz) brakes against the same corrected distance.
  local k = C.STOP_PREDICT_SCALE or 1.0
  if k ~= 1.0 and psx then
    psx = math.floor(sx + (psx - sx) * k + 0.5)
    psy = math.floor(sy + (psy - sy) * k + 0.5)
  end
  return psx, psy, tr
end

--- Tank-aware shot simulation: same as simulate_shot but also checks
--- for tank hits on the engine's hit circle (tank_hit_radius; the old
--- 128 wu box when C.SHOT_SIM_ENGINE_EXACT is false). Returns entries with
--- hit_type=0 (tile) or hit_type=1 (tank hit, hit_id=player_num).
--- Shell stops on the first tank hit (consumed).
--- tanks: array of {wx=, wy=, player_num=} entries.
--- owner_player: the firing player (excluded from hit checks).
function M.simulate_shot_with_tanks(ox, oy, tx, ty, shooter_type, sight_len, tanks, owner_player)
  if not cpf_simulate_shot_with_tanks then
    return M.simulate_shot(ox, oy, tx, ty, shooter_type, sight_len)
  end
  return cpf_simulate_shot_with_tanks(
    math.floor(ox + 0.5), math.floor(oy + 0.5),
    math.floor(tx + 0.5), math.floor(ty + 0.5),
    shooter_type or M.SHOT_TANK,
    sight_len or 0,
    tanks,
    owner_player,
    C.SHOT_SIM_ENGINE_EXACT ~= false)
end

function M.get_overlay(mx, my)
  if not cpf_get_overlay then return 0 end
  return cpf_get_overlay(mx, my)
end

function M.get_danger(mx, my)
  if not cpf_get_danger then return 0 end
  return cpf_get_danger(mx, my)
end

function M.astar_log_enable(path)
  if cpf_astar_log_enable then cpf_astar_log_enable(path) end
end

function M.astar_log_set_tick(tick)
  if cpf_astar_log_set_tick then cpf_astar_log_set_tick(tick) end
end

M.SHOT_TANK = 0
M.SHOT_PILL = 1
M.SHOT_HIT_TILE = 0
M.SHOT_HIT_TANK = 1

--- Estimate LGM travel time in game ticks (world coordinates).
--- Returns ticks to arrive, or -1 if stuck/blocked.
function M.lgm_travel_ticks(sx, sy, dx, dy, bless_mx, bless_my, max_ticks, stuck_ticks)
  return cpf_lgm_travel_ticks(sx, sy, dx, dy, bless_mx, bless_my, max_ticks, stuck_ticks)
end

--- Estimate LGM travel time in game ticks (map coordinates).
--- Converts to tile centers internally. Returns ticks or -1.
function M.lgm_travel_ticks_map(smx, smy, dmx, dmy, bless_mx, bless_my, max_ticks, stuck_ticks)
  return cpf_lgm_travel_ticks_map(smx, smy, dmx, dmy, bless_mx, bless_my, max_ticks, stuck_ticks)
end
-- The wrapper above, kept: while M.lgm_travel_ticks_map is still this
-- function (a test may put its own there), C may run the same walk itself
-- (pilltake_v2_old.lua world_inp, inp.c_reach).
M.LGM_TTM_WRAP = M.lgm_travel_ticks_map

--- The SAME walk as lgm_travel_ticks_map, but handing back WHERE the man is
--- on each tick instead of only how long he takes. `out` is a table the caller
--- owns and reuses; it is filled as a flat pair list -- out[2i-1] = world x,
--- out[2i] = world y at the END of walk tick i (ENGINE ticks) -- and the
--- return value is how many pairs were written (0 if he cannot take a step).
--- Entries past that count are stale and must not be read.
---
--- Because it is the same simulation, the positions belong to the trip whose
--- length lgm_travel_ticks_map prices: the overlay drawn from them cannot
--- disagree with the cost the pool charged.
function M.lgm_walk_path(smx, smy, dmx, dmy, bless_mx, bless_my,
                         max_ticks, stuck_ticks, out)
  return cpf_lgm_walk_path(smx, smy, dmx, dmy, bless_mx, bless_my,
                           max_ticks, stuck_ticks, out)
end

--- Mark the tiles the LGM cannot walk onto so the LGM travel sim treats them
--- as walls, and the tiles he walks at road speed whatever the terrain. The
--- bot's brain map (pf->map) is PURE TERRAIN — it carries no pill or base
--- overlay — so the sim can't see live pills (engine manspeed 0), enemy bases
--- (basesCantDrive) or dead pills (engine manspeed = road, whatever is under
--- the pill: man_dead_pill_terrain_speed 0) on its own. The brain stamps all
--- three here each tick. `tiles` and `road_tiles` are arrays of { mx, my }
--- pairs; the overlay is cleared and rebuilt each call, and a wall wins over a
--- road mark on the same tile. Call once per tick before any
--- lgm_travel_ticks_map check.
function M.set_lgm_blocked(tiles, road_tiles)
  return cpf_set_lgm_blocked(tiles or {}, road_tiles or {})
end

--- Estimate tank travel time in game ticks along a straight line.
--- Simulates tick-by-tick movement using the brain's terrain speed table,
--- tracking boat state transitions. No obstacle avoidance — if the line
--- crosses impassable terrain (speed 0), returns -1.
---
--- Use this for timing overlaps (e.g. "how long until the tank reaches
--- the standoff?") rather than for pathfinding.
---
--- @param sx        integer  Start map tile X
--- @param sy        integer  Start map tile Y
--- @param dx        integer  Destination map tile X
--- @param dy        integer  Destination map tile Y
--- @param in_boat   boolean  Whether the tank starts in a boat
--- @param max_ticks integer|nil  Simulation cutoff (default 4000)
--- @param stuck_ticks integer|nil  Same-tile timeout (default 200)
--- @return integer  Estimated ticks to arrive, or -1 if blocked/stuck
--- Trace the full Dijkstra path from source to (dx,dy).
--- Returns array of {x=, y=} waypoints (source first, dest last), or nil.
--- Uses the best slate of the given kind.
function M.dijkstra_trace_path(kind, dx, dy)
  return cpf_dijkstra_trace_path(kind, dx, dy)
end

--- Multi-slate trace: walks slates of `kind` in started_tick descending
--- order, returns the trace from the first slate where (dx, dy) is
--- reachable. Use this when the cost was found via lookup_by_kind's
--- older-slate fallback — the single-slate dijkstra_trace_path picks
--- the "best" slate which may be a newer one that hasn't expanded to
--- (dx, dy) yet, returning nil even though some other slate has it.
--- max_steps (optional, default 64, at most 2048): the path is cut to its
--- first max_steps tiles from the source.
function M.dijkstra_trace_path_by_kind(kind, dx, dy, max_steps)
  return cpf_dijkstra_trace_path_by_kind(kind, dx, dy, max_steps)
end

function M.estimate_tank_travel_ticks(sx, sy, dx, dy, in_boat, max_ticks, stuck_ticks)
  return cpf_estimate_tank_travel_ticks(sx, sy, dx, dy, in_boat,
                                         max_ticks or 4000, stuck_ticks or 200)
end

--- Find front-line points (influence sign-change boundaries).
--- Returns flat array {x1, y1, x2, y2, ...} of map coordinates.
function M.find_front_line()
  return cpf_find_front_line()
end

--- Shells remaining on arrival at (x,y) from the freshest Dijkstra slate of
--- the given kind. Returns nil if the slate hasn't reached that tile yet.
--- Valid after smart_cost when Dijkstra was the cost source.
function M.dijkstra_shells_at(kind, x, y)
  return cpf_dijkstra_shells_at(kind, x, y)
end

--- Shells remaining on arrival at (x,y) from the last cost_to call.
--- Valid after smart_cost when A* was used (Dijkstra off or tile not reached).
function M.astar_shells_at(x, y)
  return cpf_astar_shells_at(x, y)
end

--- Debug: trace full path after a completed search.
--- @return table  Array of {x=, y=} steps from src to dest.
function M.trace_path()
  return cpf_trace_path()
end

--- Trace the most-recent A* search's path to (dx, dy) regardless of
--- pf->status. Use immediately after cost_to() — its cleanup
--- (status=-1, dest_x/y=-1) makes the regular trace_path() return
--- empty even when the search reached dest, but the closed/parent
--- state is still readable in the current epoch.
--- @return table  Array of {x=, y=} steps, or empty if dest wasn't reached.
function M.trace_last_search(dx, dy)
  return cpf_trace_last_search(dx, dy)
end

--- smart_cost with a specific pill's local danger contribution removed.
--- Use for attack_pill travel estimates: the bot will neutralise the target
--- pill on the way, so its stamped danger field shouldn't inflate the path.
---
---   pill_contrib: threat.pill_contrib[pill_my*256+pill_mx] — per-tile
---     danger values stamped by that pill (nil = no contribution, returns raw).
---
--- Traces the Dijkstra path (falling back to the last A* trace) and sums
--- pill_contrib[tile] * (16/terrain_speed) for each path tile, then
--- subtracts from raw cost.  Same formula as the Dijkstra step:
---   danger * danger_scale * (16/speed)  with danger_scale = 1.
--- Same as smart_cost_minus_pill_danger but NO A* fallback. Returns
--- math.huge when Dijkstra hasn't reached the destination — caller
--- (typically update_pool_cache) treats this as "defer; recompute
--- next replan cycle."
function M.smart_cost_minus_pill_danger_dij_only(kind, dx, dy,
                                                  pill_contrib, pill_mx, pill_my,
                                                  in_boat)
  local raw = M.smart_cost_dij_only(kind, dx, dy, in_boat)
  if raw >= 1e29 then return raw end

  local path = M.dijkstra_trace_path_by_kind(kind, dx, dy)
  if not path or #path == 0 then return raw end

  local reduction = 0
  local ts        = C.TERRAIN_SPEED
  for i = 1, #path, 2 do
    local nx, ny = path[i], path[i+1]
    if pill_mx and nx == pill_mx and ny == pill_my then
      reduction = reduction + 32767
    end
    if pill_contrib then
      local p = pill_contrib[ny * 256 + nx]
      if p then
        local tt  = bit.band(get_terrain(nx, ny), 0x0F)
        local spd = (ts and ts[tt]) or 16
        if spd <= 0 then spd = 16 end
        reduction = reduction + p * (16 / spd)
      end
    end
  end
  return math.max(0, raw - reduction)
end

function M.smart_cost_minus_pill_danger(kind, sx, sy, dx, dy,
                                         pill_contrib, pill_mx, pill_my,
                                         in_boat, shells, trees, mines, armour)
  local raw = M.smart_cost(kind, sx, sy, dx, dy, in_boat, shells, trees, mines, armour)
  if raw >= 1e29 then return raw end

  local path = M.dijkstra_trace_path_by_kind(kind, dx, dy)
  if not path or #path == 0 then
    path = M.trace_last_search(dx, dy)
  end
  if not path or #path == 0 then return raw end

  local reduction = 0
  local ts        = C.TERRAIN_SPEED
  for i = 1, #path, 2 do
    local nx, ny = path[i], path[i+1]
    if pill_mx and nx == pill_mx and ny == pill_my then
      reduction = reduction + 32767
    end
    if pill_contrib then
      local p = pill_contrib[ny * 256 + nx]
      if p then
        local tt  = bit.band(get_terrain(nx, ny), 0x0F)
        local spd = (ts and ts[tt]) or 16
        if spd <= 0 then spd = 16 end
        reduction = reduction + p * (16 / spd)
      end
    end
  end
  return math.max(0, raw - reduction)
end

return M
