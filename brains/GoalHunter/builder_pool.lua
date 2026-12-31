local bit = require('bitcompat')
-- =========================================================================
-- GoalHunter/builder_pool.lua — LGM side-quests as a parallel track
--
-- A SECOND ARBITER FOR A SECOND RESOURCE. goals.lua's pool decides what the
-- TANK does. This one decides what the MAN does. They are not the same
-- question and, before this module, only one of them was ever asked: builder
-- dispatch was slaved to the tank's goal, so a correct tank goal could sit on
-- an idle LGM for hundreds of ticks while a four-tree errand went undone.
--
-- The incident (20260901_160325_1_par2 bot2, t=21071-21661): bot2's own
-- blocker p15 at (125,114) dies to return fire at 21471. For 190 ticks the LGM
-- sits IN THE TANK with 13 trees, six tiles from the corpse, while the tank
-- (correctly) finishes its take. At 21661 a 1.6 bot drives over p15 and owns
-- it. Four trees would have made it a live friendly pill -- undriveable, race
-- over. The tank goal was right; the architecture lost the pill.
--
-- POOL, NOT QUEUE. Scored candidates compete every tick like the goal pool;
-- the winner (if any) gets the one LGM. Nothing is remembered between ticks
-- except the ACTIVE JOB (the man is already walking) and the claim we advert
-- to allies.
--
-- WHAT IS NOT A POOL ROW: walls, placements, sea legs. Those are goal-owned
-- work with no existence outside their goal. builder.set_mode still turns them
-- into a MODE, and a goal-tied mode pre-empts the pool outright (mode_owned).
-- The pool never negotiates with a pill take's wall building; it loses to it
-- by construction.
--
-- Three job types, and rebuild outranks farm ALWAYS (a corpse has a clock; a
-- forest does not), which falls out of the value constants rather than being
-- special-cased:
--   rebuild  a 0-HP friendly pill inside the leash -> 4 trees make it live
--   topup    a damaged-but-alive friendly pill inside the leash
--   farm     opportunistic wood -- up to FOUR rows since 2026-09-06, the
--            nearest forest in each of four 90-degree wedges (N/E/S/W), so a
--            near forest the man cannot straight-line to loses to a clear one
--
-- Print2 contract (one line per tick for the verdict, one per event):
--   BUILDER_POOL t=.. owner=.. elig=..      the per-tick verdict + counts
--   BP_DISPATCH  t=.. job=.. target=..      the man just left on a side-quest
--   BP_DENY      t=.. job=.. reason=..      a row that could have won, did not
--   BP_DONE      t=.. job=.. outcome=..     he came home and the job took
--   BP_ABORT     t=.. job=.. why=..         he came home and it did not
--   BP_SEED_DROP t=.. target=.. reason=..   a feeder named a pill that is gone
--   BP_ALLY_CAPTURE t=.. pill#.. BLOCKED/RELEASED  an ally is driving over to
--                                           SCOOP this corpse; edge-triggered
--                                           on (tile, ally), never per tick
-- ...plus REPAIR_SPLIT (goals.lua), which is the tank goal standing down
-- because the man can already walk the job from where the tank is.
-- =========================================================================

local C      = require("constants")
local U      = require("util")
local danger = require("danger")
local threat = require("threat")
local PP     = require("pill_portfolio")
local ally_state = require("ally_state")
local print2 = require("print2")
local PR     = require("pool_render")   -- the row / panel text
local viz    = require("viz")
local spike  = require("spike")   -- spike care (C.SPIKE_REPAIR_PRIORITY)
local RS     = require("repair_standoff")  -- C.REPAIR_STANDOFF_ENABLED
local QR     = require("quick_repair")     -- C.QUICK_REPAIR_ON_TAKE

local M = {}
-- Leaf zone timers for the profile (BRAIN_PROFILE only, optimize.zone*).
local OPT = require("optimize")

-- 2026-11-03 REPAIR_STANDOFF: pick (or keep) the repair_pill standoff square.
-- init.lua calls this once per tick before steering; steering and the feeder
-- read the record through M.RS.active.
M.RS = RS
function M.standoff_update(state, world, info, now)
  return RS.update(state, world, info, now)
end

-- Deterministic type ordering for tie-breaks (and the claim wire format).
local TYPE_RANK = { rebuild = 1, topup = 2, farm = 3 }
M.TYPE_RANK = TYPE_RANK

-- Farm wedges (BUILDER_POOL_FARM_SECTORS = 4). Fixed indices, because the
-- emission order of the rows is these indices and the pool's tie-breaks have
-- to be reproducible from a log line: N, E, S, W, always.
local WEDGE_N, WEDGE_E, WEDGE_S, WEDGE_W = 1, 2, 3, 4
local WEDGE_NAME = { "N", "E", "S", "W" }

-- -------------------------------------------------------------------------
-- repair_leash: how far a REBUILD/TOPUP target may sit from the tank.
--
-- Two leashes now, and every reader has to ask for the right one: repair rows
-- reach BUILDER_POOL_REPAIR_LEASH (11 tiles, measured by M.leash_dist) under the linear
-- formula, the farm row keeps BUILDER_POOL_LEASH (8). Gated on
-- BUILDER_POOL_REPAIR_LINEAR so `preset=keel` puts BOTH back to 8 with one
-- entry. Exported because goals.lua's REPAIR_SPLIT prints the number it hands
-- off at, and a panel that names a radius the code does not use is worse than
-- no panel at all.
-- -------------------------------------------------------------------------
function M.repair_leash()
  if C.BUILDER_POOL_REPAIR_LINEAR then
    return C.BUILDER_POOL_REPAIR_LEASH or 11
  end
  return C.BUILDER_POOL_LEASH or 8
end

-- -------------------------------------------------------------------------
-- leash_dist: the distance every builder leash test measures, tank tile to
-- target tile. The engine's builder walks a straight line, so with
-- BUILDER_LEASH_EUCLID (default true) this is the straight-line distance:
-- Manhattan said a pill on the diagonal was up to 41% further than the walk
-- really is, and a dead pill at Euclid 8 / Manhattan 12 sat out_of_leash
-- while the man could have reached it. false = the old Manhattan measure.
-- The leash values (8, 11, 15) are unchanged.
-- -------------------------------------------------------------------------
function M.leash_dist(ax, ay, bx, by)
  return U.leash_dist(ax, ay, bx, by)   -- the one builder walk measure (util.lua)
end

-- A leash distance for a log or panel line: one decimal when it is not a
-- whole number (Euclid), the old integer text when it is (Manhattan).
function M.fmt_ld(d)
  return U.fmt_ld(d)
end

-- -------------------------------------------------------------------------
-- front_distance: tiles from (mx,my) to the nearest front-line tile.
--
-- "Front distance" is the plan's CLOCK: a dead pill at the contact line is
-- ticking (the enemy is right there and will drive over it); one deep in our
-- rear can wait all game. The influence map already knows where the line is --
-- PP.on_front_line mirrors brainPathfinderFindFrontLine -- so this is a plain
-- chebyshev ring scan outward, stopping at the first hit.
--
-- Returns the distance in tiles, or FRONT_MAX when no front tile is within
-- that radius ("the clock has stopped"). Memoised per (tile, tick): the same
-- pill is asked about by discovery, by scoring and by the panel.
-- -------------------------------------------------------------------------
function M.front_distance(state, mx, my)
  local cap = C.BUILDER_POOL_FRONT_MAX_TILES or 12
  local now = state.tick or 0
  local memo = state._bp_front
  if not memo or memo.tick ~= now then
    memo = { tick = now, v = {} }
    state._bp_front = memo
  end
  local key = my * 256 + mx
  local hit = memo.v[key]
  if hit ~= nil then return hit end
  local found = cap
  for r = 0, cap do
    local any = false
    if r == 0 then
      any = PP.on_front_line(mx, my)
    else
      -- Chebyshev ring: the four edges of the r-box, corners included once.
      for d = -r, r do
        if PP.on_front_line(mx + d, my - r) or PP.on_front_line(mx + d, my + r)
           or PP.on_front_line(mx - r, my + d) or PP.on_front_line(mx + r, my + d) then
          any = true
          break
        end
      end
    end
    if any then found = r; break end
  end
  memo.v[key] = found
  return found
end
-- -------------------------------------------------------------------------
-- route_forecast: WHERE THE TANK WILL BE, walked along its own planned route.
--
-- Not a straight line from heading and speed. A tank on a goal is following a
-- route the navigator has already computed and steering is already driving --
-- state.pf.path_chain, the committed chain from cpf.trace_path /
-- cpf.dijkstra_trace_path (steering.lua ~line 614), a FLAT array
-- {x1,y1,x2,y2,...} from the search source to the destination. steer.steer
-- runs at init.lua:6685 and builder_pool.update at init.lua:7650, SAME tick,
-- so the chain read here is this tick's. Nothing is recomputed: no A*, no
-- Dijkstra, no second trace.
--
-- Walked once per tick and memoised on `state`, as a cumulative TIME profile:
-- t[i] = brain ticks to reach waypoint i from the tank. Every row then reads
-- its own horizon off the same profile instead of re-walking the chain.
--
-- MEMO KEY: the tick AND the chain table itself. lgm_trip is also asked from
-- goals.lua (builder_can_repair) and from the repair feeder, and the GOAL POOL
-- RUNS BEFORE STEERING (init.lua: goals, then steer.steer at 6685, then
-- bpool.update at 7650). Keying on the tick alone would let the first caller
-- of the tick freeze LAST tick's route into the memo and hand it to the pool
-- after steering had already replaced it. steering assigns a fresh table on
-- every completed search (cpf.trace_path returns a new one), so comparing the
-- table identity rebuilds exactly when the route really changed and at no
-- other time -- every caller still sees one answer per route, and it is
-- always the freshest route that caller could have seen.
--
-- SPEED, from the engine and not guessed:
--   * bolo_map.h:71-83 MAP_SPEED_T* is the tank's per-terrain speed CAP
--     (road 16, grass 12, forest 6, swamp/crater/rubble/river 3, refbase and
--     boat 16, building/halfbuilding/pillbox 0). C.MAP_SPEED mirrors it.
--   * tank.c:2028 displace = mapGetSpeed(...) and the tank's `speed` field
--     converges on it (TANK_ACCELERATE_RATE up, TANK_TERRAIN_DECEL_RATE down).
--   * tank.c:1614-1621 each tankUpdate does residualSpeed += speed and moves
--     utilCalcDistance(angle, residualSpeed) WORLD UNITS -- so `speed` is WU
--     per tankUpdate.
--   * server_sim_tick.c:319 tankUpdate runs on the keys half-tick and :766
--     lgmUpdate on the game half-tick, one of each per 20 ms frame, and
--     server_lifecycle.c:583 / luabrainshandler.c:1216 run ONE brain think per
--     frame. So one brain tick = one tankUpdate = one LGM walk-sim tick, and
--     C.MAP_SPEED is already WU per BRAIN tick. No conversion.
-- A tile step is 256 WU orthogonally and 256 x sqrt(2) diagonally, so the
-- cost of entering tile i is (step WU) / MAP_SPEED[terrain of tile i].
--
-- Returns the memo, or nil when there is no usable route:
--   { n, x[], y[], t[] }          -- t[1] = 0, at the tank's own tile
-- "Usable" means the chain has at least two waypoints AND one of them is
-- within BUILDER_POOL_RETURN_PREDICT_ROUTE_SNAP tiles of the tank. A chain
-- left over from a goal the tank has since abandoned is not a plan, and
-- predicting along it would be worse than not predicting at all.
-- -------------------------------------------------------------------------
-- live_chain (C.BUILDER_POOL_RETURN_PREDICT_LIVE_ROUTE, fix 2026-12-08):
-- the route steering is driving THIS tick. state.pf.path_chain is not always
-- that: steering.lua takes cpf.trace_path() first, which reads the LAST A*
-- search, and only traces the Dijkstra when that is empty. An A* search that
-- once finished stays "done" until the next A* search, and most navigation is
-- Dijkstra now, so its old trace comes back for the rest of the game. Arena
-- fwd_bias M2A s1: at t=1148 the tank asked for its own tile (109,126), the
-- Dijkstra had no step, A* finished with the 1-tile path (109,126), and from
-- then on every path_chain was that one point (6121 of 7256 ticks). At t=1371
-- the tank at (119,126) drove to the base (139,126) on a 21-tile Dijkstra
-- route, but the chain was {109,126}: "no_route", the tank predicted to stay,
-- and the man's chase after it never priced.
-- Current = the chain holds steering's next step this tick (pf.next_mx/my),
-- the same test fwd_forecast makes. Not current: the Dijkstra trace to
-- pf.dest (the slate the next step came from), when IT holds the next step.
-- Neither: nil, so the forecast falls back to the tank's own tile.
-- Returns chain-or-nil, source ("chain" / "dij" / a reason).
local function chain_has(chain, x, y)
  for i = 1, #chain - 1, 2 do
    if chain[i] == x and chain[i + 1] == y then return true end
  end
  return false
end
local function live_chain(state, chain)
  local pf = state.pf
  if not pf or (pf.status ~= "done" and pf.status ~= "running") then
    return nil, "pf_" .. tostring(pf and pf.status)
  end
  local nx, ny = pf.next_mx, pf.next_my
  if not nx or nx < 0 then return nil, "no_next" end
  if chain and #chain >= 4 and chain_has(chain, nx, ny) then return chain, "chain" end
  local dx, dy = pf.dest_mx, pf.dest_my
  if not dx or dx < 0 or type(cpf_dijkstra_trace_path) ~= "function" then
    return nil, "no_dest"
  end
  local tr = cpf_dijkstra_trace_path(0, dx, dy)   -- 0 = cpf.KIND_NORMAL
  if tr and #tr >= 4 and chain_has(tr, nx, ny) then
    state._bp_last_trace = { dx = dx, dy = dy, tr = tr }
    return tr, "dij"
  end
  -- The Dijkstra has no trace on the tick it is rebuilt (arena fwd_bias M2A
  -- s1: nil on every tick t = 1 mod 10, and the pool dispatched on t=2161).
  -- The last good trace to the same destination still serves while it holds
  -- steering's next step.
  local last = state._bp_last_trace
  if tr == nil and last and last.dx == dx and last.dy == dy
     and chain_has(last.tr, nx, ny) then
    return last.tr, "dij_last"
  end
  return nil, "not_current"
end
M._live_chain = live_chain   -- unit tests

local function route_forecast(state, info)
  local now = state.tick or 0
  local pf = state.pf
  local chain = pf and pf.path_chain
  local memo = state._bp_route
  -- LIVE_ROUTE: the answer also depends on steering's next step and the
  -- destination (live_chain), which can change while the chain table stays.
  local live = C.BUILDER_POOL_RETURN_PREDICT_LIVE_ROUTE
  if memo and memo.tick == now and memo.chain == chain
     and (not live or (pf and memo.st == pf.status and memo.nx == pf.next_mx
                       and memo.ny == pf.next_my and memo.dx == pf.dest_mx
                       and memo.dy == pf.dest_my)) then
    return memo.ok and memo or nil
  end
  memo = { tick = now, chain = chain, ok = false }
  if live and pf then
    memo.st, memo.nx, memo.ny = pf.status, pf.next_mx, pf.next_my
    memo.dx, memo.dy = pf.dest_mx, pf.dest_my
  end
  state._bp_route = memo
  -- memo.chain stays steering's table (the memo key); the walk below may use
  -- the live Dijkstra trace instead.
  if live then
    local src
    chain, src = live_chain(state, chain)
    memo.chain_src = src
    if not chain then memo.why = "no_route_" .. src; return nil end
  end

  local nwp = chain and math.floor(#chain / 2) or 0
  if nwp < 2 then memo.why = "no_route"; return nil end

  local tmx = bit.rshift(info.tankx, 8)
  local tmy = bit.rshift(info.tanky, 8)
  -- Snap to the chain: its own first point is where the SEARCH started, which
  -- the tank has since driven away from. Nearest waypoint by squared tile
  -- distance, the same walk steering.lua does when A* restarts (~line 626).
  -- Deterministic: strictly-less keeps the FIRST (lowest index) of any tie, so
  -- the forecast never depends on scan order.
  local best_i, best_d = nil, math.huge
  for i = 1, nwp do
    local dx = chain[2 * i - 1] - tmx
    local dy = chain[2 * i] - tmy
    local d = dx * dx + dy * dy
    if d < best_d then best_d, best_i = d, i end
  end
  local snap = C.BUILDER_POOL_RETURN_PREDICT_ROUTE_SNAP or 2
  if best_d > snap * snap then
    memo.why = "route_stale"
    return nil
  end
  if best_i >= nwp then memo.why = "route_ended"; return nil end

  -- Walk forward, accumulating brain ticks, until the horizon cap is reached
  -- or the route runs out. Entry 1 of the profile is the tank's own tile at
  -- t = 0, so a horizon of 0 predicts "here" and every fallback is the same
  -- answer as a zero-length walk.
  local cap = C.BUILDER_POOL_RETURN_PREDICT_MAX_TICKS or 400
  local xs, ys, ts = { tmx }, { tmy }, { 0 }
  local n = 1
  local acc = 0
  local px, py = tmx, tmy
  for i = best_i + 1, nwp do
    local nx, ny = chain[2 * i - 1], chain[2 * i]
    local dx, dy = nx - px, ny - py
    if dx ~= 0 or dy ~= 0 then
      local spd = C.MAP_SPEED[U.ttype(nx, ny)] or 12
      if spd <= 0 then break end                 -- route into a wall: stop
      local wu = 256 * math.sqrt(dx * dx + dy * dy)
      acc = acc + wu / spd
      if acc > cap then break end
      n = n + 1
      xs[n], ys[n], ts[n] = nx, ny, acc
      px, py = nx, ny
    end
  end
  if n < 2 then memo.why = "route_no_progress"; return nil end
  memo.ok, memo.n, memo.x, memo.y, memo.t = true, n, xs, ys, ts
  memo.why = "route"
  return memo
end
M.route_forecast = route_forecast

-- The forecast as a printable "(x,y)@ticks,..." list, for BP_PRED. Called only
-- from inside a print2 argument, so lua_strip removes every call and opt/
-- never runs it.
local function route_str(fc)
  if not (fc and fc.ok) then return "none" end
  local wp = {}
  for i = 1, fc.n do
    wp[i] = string.format("(%d,%d)@%.0f", fc.x[i], fc.y[i], fc.t[i])
  end
  return table.concat(wp, ",")
end

-- -------------------------------------------------------------------------
-- C.BUILDER_FORWARD_BIAS (2026-12-07, Andrew): keep the builder AHEAD of the
-- tank. Three helpers, all inert with the knob off (their callers do not
-- call them then):
--   M.fwd_note        one position sample per tick (M.update calls it)
--   M.travel_dir      the tank's travel direction, a unit vector or nil
--   M.farm_fwd_factor the farm row's tripcost multiplier
--   M.slow_build_tile the slow-terrain road tile (init.lua state.slow_build)
-- -------------------------------------------------------------------------
local FWD_MOVE_TICKS = 8   -- "moving" = the tank's position changed in this many ticks

-- fwd_forecast (fix 2026-12-08, Andrew approved): route_forecast, but only
-- when it is the tank's CURRENT route. state.pf.path_chain can be a trace of
-- another search (cpf.trace_path reads the last A* run, which other callers
-- also start): S3 swamp s5 t=3498, tank on (115,126) going east, next step
-- (116,126), chain (139,126) -> ... -> (111,125) one row off and backwards;
-- the snap (2 tiles) took it, and the "ahead" road went to (114,125), behind
-- the tank. Current = the forecast's first step after the tank's tile is
-- steering's next step this tick (state.pf.next_mx/my). Not current, or
-- fewer than 2 points: nil, so the callers use their no-route answer (the
-- tank's own tile; for travel_dir the heading).
local function fwd_forecast(state, info)
  local fc = route_forecast(state, info)
  if not fc or fc.n < 2 then return nil end
  local pf = state.pf
  local nx, ny = pf.next_mx, pf.next_my
  if not nx or nx < 0 or fc.x[2] ~= nx or fc.y[2] ~= ny then return nil end
  return fc
end
M.fwd_forecast = fwd_forecast

function M.fwd_note(state, info, now)
  local h = state._bfwd_hist
  if not h then h = {}; state._bfwd_hist = h end
  local k = now % FWD_MOVE_TICKS + 1
  local e = h[k]
  if not e then e = {}; h[k] = e end
  e.t, e.x, e.y = now, info.tankx, info.tanky
end

-- travel_dir: returns dx, dy (a unit vector in tile space, +y = south), src.
--   1. "route":   toward the route point BUILDER_FORWARD_PATH_TILES tiles
--                 ahead (fwd_forecast: the snapped state.pf.path_chain,
--                 only when it is the current route), or the route's end
--                 when it is shorter.
--   2. "heading": the tank's angle (0 = N, clockwise, 256 per turn) when its
--                 position changed in the last FWD_MOVE_TICKS ticks. With no
--                 sample from those ticks, info.speed > 0 decides instead.
--   3. nil, "none": the tank is not moving.
-- Memoised per (tick, chain): steering replaces the chain between the
-- slow-road pick (before steering) and the farm rows (after it).
function M.travel_dir(state, info, now)
  now = now or state.tick or 0
  local chain = state.pf and state.pf.path_chain
  local m = state._bfwd
  if m and m.tick == now and m.chain == chain then return m.dx, m.dy, m.src end
  m = { tick = now, chain = chain, src = "none" }
  state._bfwd = m
  local twx, twy = info.tankx / 256, info.tanky / 256
  local fc = fwd_forecast(state, info)
  if fc then
    local want = C.BUILDER_FORWARD_PATH_TILES or 3
    local x1, y1 = fc.x[1], fc.y[1]
    local pick = fc.n
    for i = 2, fc.n do
      local ddx, ddy = fc.x[i] - x1, fc.y[i] - y1
      if ddx * ddx + ddy * ddy >= want * want then pick = i; break end
    end
    local vx, vy = fc.x[pick] + 0.5 - twx, fc.y[pick] + 0.5 - twy
    local len = math.sqrt(vx * vx + vy * vy)
    if len > 1e-6 then
      m.dx, m.dy, m.src, m.px, m.py = vx / len, vy / len, "route", fc.x[pick], fc.y[pick]
      return m.dx, m.dy, m.src
    end
  end
  local moved, seen = false, false
  local h = state._bfwd_hist
  if h then
    for k = 1, FWD_MOVE_TICKS do
      local e = h[k]
      if e and e.t < now and now - e.t <= FWD_MOVE_TICKS then
        seen = true
        if e.x ~= info.tankx or e.y ~= info.tanky then moved = true; break end
      end
    end
  end
  if not seen then moved = (info.speed or 0) > 0 end
  local a = info.tank_angle or info.direction
  if moved and a then
    local r = a * C.TWO_PI / 256
    m.dx, m.dy, m.src = math.sin(r), -math.cos(r), "heading"
  end
  return m.dx, m.dy, m.src
end

-- farm_fwd_factor: the tripcost multiplier for a farm row's forest (fx, fy)
-- from the angle between the travel direction and tank->forest:
--   <= 45 deg  BUILDER_FORWARD_FARM_AHEAD (0.7)
--   45..135    1.0
--   > 135 deg  BUILDER_FORWARD_FARM_BEHIND (1.5)
-- No travel direction, or the forest under the tank: 1.0.
-- Returns factor, angle in degrees (nil when none), the direction's src.
local COS45 = math.sqrt(0.5)
function M.farm_fwd_factor(state, info, now, fx, fy)
  local dx, dy, src = M.travel_dir(state, info, now)
  if not dx then return 1.0, nil, src end
  local vx, vy = fx + 0.5 - info.tankx / 256, fy + 0.5 - info.tanky / 256
  local len = math.sqrt(vx * vx + vy * vy)
  if len < 1e-6 then return 1.0, nil, src end
  local c = (dx * vx + dy * vy) / len
  if c > 1 then c = 1 elseif c < -1 then c = -1 end
  local deg = math.deg(math.acos(c))
  if c >= COS45 - 1e-9 then
    return C.BUILDER_FORWARD_FARM_AHEAD or 0.7, deg, src
  elseif c < -COS45 - 1e-9 then
    return C.BUILDER_FORWARD_FARM_BEHIND or 1.5, deg, src
  end
  return 1.0, deg, src
end

-- farm_block_fwd (fix 2026-12-08, Andrew's M1 report): discovery offers the
-- NEAREST forest square of each wedge, and farm_fwd_factor gives every
-- square inside the 45 deg cone the same x0.7, so in a forest block the
-- nearer square always won, even when the next one along the travel
-- direction was only a little further. M1 s1 t=1148: tank (109,126) going
-- east; (111,124) trip 112 x 0.70 score 24 dispatched; (112,124) trip 144
-- x 0.70 score 13, below_min_score. Now: each 8-neighbour forest square of
-- a passing farm row whose centre is further along the travel direction
-- (dot product with M.travel_dir, from the tank's position) is scored as
-- its own row with one more x BUILDER_FORWARD_FARM_AHEAD on its tripcost
-- (it is ahead of the row's square; no new number). The best of them that
-- passes every gate and scores >= the row replaces the row: with the same
-- danger, that is trip(alt) x 0.7 <= trip(row) (144 x 0.7 = 101 <= 112).
-- Ties between neighbours: the higher score, then further along, then the
-- scan order (dy, dx ascending). One step only (the alt's own neighbours
-- are not asked). No travel direction, or the row rejected: nil.
-- Three checks (round 2, 2026-12-08; the fresh-opt arena runs: S2A trip 2
-- stepped (109,128) -> (110,129) behind the tank, out 331 vs 183; M2A trip
-- 1 stepped (117,128) -> (118,128) through the forest, out 208 vs 159 and
-- no second trip). A neighbour is asked only when
--   1. "behind": it is ahead of the tank's CURRENT position (along > 0);
--   2. "wider":  it is no further from the tank's line of travel than the
--                row's square (|cross(dir, square - tank)|);
--   3. "forest_walk": the man's walk out to it (lgm_trip out ticks) is at
--                most one grass tile (BUILDER_POOL_GRASS_TICKS_PER_TILE)
--                longer than to the row's square. A walk through a forest
--                square (man speed 8, not 16) costs more than that. The
--                straight-line test would also refuse M1 (the line to
--                (112,124) clips the corner of (111,124)); the walk sim
--                says +16 there, M2A +32.
-- 1 and 2 are tested before the walk sim; 3 after it.
-- One FARM_BLK_FWD line per wedge each time its verdict changes; each
-- neighbour names the check that blocked it.
local BLK_EPS = 1e-9
function M.farm_block_fwd(state, world, info, now, row, ctx)
  if row.type ~= "farm" or row.reject or row.forced or not row.fwd_deg then return nil end
  local dx, dy = M.travel_dir(state, info, now)
  if not dx then return nil end
  local twx, twy = info.tankx / 256, info.tanky / 256
  local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  local function along(x, y) return (x + 0.5 - twx) * dx + (y + 0.5 - twy) * dy end
  local function wide(x, y) return math.abs((y + 0.5 - twy) * dx - (x + 0.5 - twx) * dy) end
  local p0 = along(row.mx, row.my)
  local w0 = wide(row.mx, row.my)
  local step = C.BUILDER_POOL_GRASS_TICKS_PER_TILE or 16
  local leash = row.leash or (C.BUILDER_POOL_LEASH or 8)
  local best, best_p
  local parts = {}
  for oy = -1, 1 do
    for ox = -1, 1 do
      local fx, fy = row.mx + ox, row.my + oy
      if (ox ~= 0 or oy ~= 0) and U.in_map(fx, fy)
         and U.ttype(fx, fy) == C.T_FOREST then
        local p = along(fx, fy)
        local w = wide(fx, fy)
        if p > p0 + BLK_EPS and p <= BLK_EPS then
          parts[#parts + 1] = string.format("(%d,%d) along=%.2f blocked=behind", fx, fy, p)
        elseif p > p0 + BLK_EPS and w > w0 + BLK_EPS then
          parts[#parts + 1] = string.format("(%d,%d) along=%.2f wide=%.2f>%.2f blocked=wider",
            fx, fy, p, w, w0)
        elseif p > p0 + BLK_EPS then
          local alt = { type = "farm", id = -(fy * 256 + fx), mx = fx, my = fy,
                        dist = U.rdist(tmx, tmy, fx, fy), leash = leash,
                        out_of_leash = (math.abs(fx - tmx) > leash
                                        or math.abs(fy - tmy) > leash) or nil,
                        wedge = row.wedge, trees_need = row.trees_need,
                        blk_x = row.mx, blk_y = row.my }
          M.score_row(state, world, info, now, alt, ctx)
          local fwalk = alt.out_ticks and row.out_ticks
                        and alt.out_ticks - row.out_ticks > step
          parts[#parts + 1] = string.format("(%d,%d) along=%.2f out=%s/%s trip=%s fwd=%.2f score=%.0f %s",
            fx, fy, p, tostring(alt.out_ticks), tostring(row.out_ticks),
            tostring(alt.trip), alt.fwd or 1, alt.score or 0,
            alt.reject and ("reject=" .. alt.reject)
              or (fwalk and string.format("blocked=forest_walk(+%d>%d)",
                                          alt.out_ticks - row.out_ticks, step))
              or "ok")
          if not alt.reject and not fwalk and alt.score >= row.score
             and (not best or alt.score > best.score
                  or (alt.score == best.score and p > best_p + BLK_EPS)) then
            best, best_p = alt, p
          end
        end
      end
    end
  end
  if #parts > 0 then
    -- Edge-triggered per wedge on the verdict (squares, trips, pick).
    local key = string.format("%d,%d:%s:%s", row.mx, row.my, tostring(row.trip),
      best and string.format("%d,%d,%s", best.mx, best.my, tostring(best.trip)) or "keep")
    state._bp_blk_keys = state._bp_blk_keys or {}
    local wk = row.wedge or "all"
    if state._bp_blk_keys[wk] ~= key then
      state._bp_blk_keys[wk] = key
      print2(string.format(
        "FARM_BLK_FWD t=%d dir=(%.2f,%.2f) row=(%d,%d) along=%.2f trip=%s fwd=%.2f score=%.0f | %s -> %s",
        now, dx, dy, row.mx, row.my, p0, tostring(row.trip), row.fwd or 1, row.score or 0,
        table.concat(parts, " | "),
        best and string.format("pick (%d,%d)", best.mx, best.my) or "keep"))
    end
  end
  return best
end

-- slow_build_pick: of the tank's tile (idx 0) and the next 2 route tiles
-- (idx 1, 2), the FARTHEST slow-terrain tile (C.ROAD_BUILD_TERRAIN) the man
-- can walk to and build on before the tank gets there:
--   man = sum over legs of (leg/2) / MAN_SPEED[from tile]
--                        + (leg/2) / MAN_SPEED[to tile]
--   eta = sum over legs of leg / MAP_SPEED[to tile]   (the tank, as route_forecast)
--   qualifies: man + LGM_BUILD_TIME < eta, and trees >= tile cost + reserve
-- Legs run from the tank's world position through the route tile centres
-- (WU; speeds are WU per brain tick). A tile the man cannot stand on (man
-- speed 0) ends the scan. None qualifies, or no current route (fwd_forecast):
-- the tank's own tile.
--
-- Net time gain (review 2026-12-07, same horizon review round 2
-- 2026-12-08; no new number). When the tank's own tile is slow terrain AND
-- buildable (C.ROAD_BUILD_TERRAIN, trees >= cost + reserve; init.lua only
-- asks then), a tile ahead must also get the tank to the same point H no
-- later than the own-tile road would. H = the far edge of the ahead tile j
-- along the route (its centre when it is the last route tile). Each stretch
-- of the way is priced at the speed of the tile it is in (MAP_SPEED; road
-- = MAP_SPEED[road]):
--   own_len = the first leg inside the own tile (tank -> where the line to
--             the first route tile centre leaves it)
--   in_1    = the rest of the first leg (inside route tile 1)
--   in_k    = half the leg into route tile k (k >= 2)
--   out_k   = half the leg out to the next route tile (0 = no next tile)
--   X       = in_j + out_j (the stretch the ahead road turns into road)
--   shared  = sum over the tiles k between (1 .. j-1) of (in_k + out_k) /
--             MAP_SPEED[k], the same either way
--   ahead time = own_len / MAP_SPEED[own] + shared + X / road
--               (the tank crawls on, no stop; the man is done before it
--               arrives: the qualify test above)
--   own time   = man_out + LGM_BUILD_TIME + own_len / road + shared
--               + X / MAP_SPEED[j]
-- man_out = tank -> own tile centre / MAN_SPEED[own tile] (the man steps
-- out; 0 at the centre). Ahead wins when ahead time <= own time. Both
-- count their own road's gain over the same way, so neither side is
-- favoured. Swamp (3) vs road (16) from the tile centre, X = 256:
-- ahead 128/3 + 256/16 = 58.7, own 20 + 128/16 + 256/3 = 113.3: ahead.
-- skip(x, y) (optional): true = never pick that tile ahead (slow_build_tile
-- passes the enemy keep-out / trip-limit test).
-- Returns x, y, idx, man ticks, eta ticks (0, 0 for the own tile), own
-- time and ahead time to H (nil when not compared).
local function own_tile_part(px, py, mx, my, cx, cy)
  local dx, dy = cx - px, cy - py
  local len = math.sqrt(dx * dx + dy * dy)
  if len < 1e-6 then return 0 end
  local t = 1
  local x0, x1, y0, y1 = mx * 256, mx * 256 + 256, my * 256, my * 256 + 256
  if dx > 0 then t = math.min(t, (x1 - px) / dx) elseif dx < 0 then t = math.min(t, (x0 - px) / dx) end
  if dy > 0 then t = math.min(t, (y1 - py) / dy) elseif dy < 0 then t = math.min(t, (y0 - py) / dy) end
  if t < 0 then t = 0 end
  return t * len
end

function M.slow_build_pick(state, world, info, now, cur_mx, cur_my, skip)
  local fc = fwd_forecast(state, info)
  if not fc then return cur_mx, cur_my, 0, 0, 0 end
  local B = package.loaded["builder"]
  local rsv = (type(B) == "table" and B.road_tree_reserve)
              and B.road_tree_reserve(state, world, info) or (C.TREE_RESERVE or 4)
  local trees = info.trees or 0
  local build = C.LGM_BUILD_TIME or 20
  local bx, by, bi, bman, beta, bown, bahd = cur_mx, cur_my, 0, 0, 0, nil, nil
  local px, py = info.tankx, info.tanky
  local pmx, pmy = cur_mx, cur_my
  local man, eta = 0, 0
  -- The same-horizon compare (comment above). own_t0 / ahd_t0 = each
  -- option's time over the own tile (own: man_out + build + own_len / road;
  -- ahead: own_len / own speed); shared = the terrain time over the route
  -- tiles before the ahead tile; nil own_t0 = the own tile is not slow and
  -- buildable: no comparison, as before.
  local own_tt = U.ttype(cur_mx, cur_my)
  local own_cost = C.ROAD_BUILD_TERRAIN[own_tt]
  local own_ts = C.MAP_SPEED[own_tt] or 0
  local own_ms = C.MAN_SPEED[own_tt] or 0
  local road_ts = C.MAP_SPEED[C.T_ROAD] or 16
  local own_t0, ahd_t0, own_len
  local shared = 0
  if own_cost and trees >= own_cost + rsv and own_ts > 0 and fc.n >= 2 then
    local ocx, ocy = cur_mx * 256 + 128, cur_my * 256 + 128
    local odx, ody = ocx - px, ocy - py
    local man_out = own_ms > 0 and math.sqrt(odx * odx + ody * ody) / own_ms or 0
    own_len = own_tile_part(px, py, cur_mx, cur_my, fc.x[2] * 256 + 128, fc.y[2] * 256 + 128)
    own_t0 = man_out + build + own_len / road_ts
    ahd_t0 = own_len / own_ts
  end
  for i = 2, math.min(fc.n, 3) do
    local nx, ny = fc.x[i], fc.y[i]
    local cx, cy = nx * 256 + 128, ny * 256 + 128
    local leg = math.sqrt((cx - px) * (cx - px) + (cy - py) * (cy - py))
    local tt = U.ttype(nx, ny)
    local ms_from = C.MAN_SPEED[U.ttype(pmx, pmy)] or 0
    local ms_to = C.MAN_SPEED[tt] or 0
    local ts = C.MAP_SPEED[tt] or 12
    if ms_from <= 0 or ms_to <= 0 or ts <= 0 then break end
    man = man + (leg / 2) / ms_from + (leg / 2) / ms_to
    eta = eta + leg / ts
    local cost = C.ROAD_BUILD_TERRAIN[tt]
    -- Times to H (the far edge of this tile) for both options.
    local own_h, ahd_h, x_len
    if own_t0 then
      local in_len = (i == 2) and (leg - own_len) or (leg / 2)
      local out_len = 0
      if i < fc.n then
        local qx, qy = fc.x[i + 1] * 256 + 128, fc.y[i + 1] * 256 + 128
        out_len = math.sqrt((qx - cx) * (qx - cx) + (qy - cy) * (qy - cy)) / 2
      end
      x_len = in_len + out_len
      own_h = own_t0 + shared + x_len / ts
      ahd_h = ahd_t0 + shared + x_len / road_ts
    end
    if cost and trees >= cost + rsv and man + build < eta
       and (not own_t0 or ahd_h <= own_h)
       and not (skip and skip(nx, ny)) then
      bx, by, bi, bman, beta = nx, ny, i - 1, man, eta
      bown, bahd = own_h, ahd_h
    end
    if own_t0 then shared = shared + x_len / ts end
    px, py, pmx, pmy = cx, cy, nx, ny
  end
  return bx, by, bi, bman, beta, bown, bahd
end

-- slow_build_tile: init.lua's state.slow_build record. Knob off: the tank's
-- own tile, exactly as before. Knob on: slow_build_pick, with one
-- SLOW_BUILD_FWD line each time the pick changes.
-- With C.BUILDER_TRIP_LIMIT on too (review 2026-12-07): a tile ahead that
-- builder.lua's send check would refuse (builder_keepout.refused: the
-- enemy keep-out, then the trip limit; nothing logged) is not picked, so
-- the pick falls back to a nearer tile or the own tile. builder.lua has no
-- fallback after refuse("slow_build"). A player's own place order (goal
-- pill_place) is exempt there, so it is here too.
function M.slow_build_tile(state, world, info, now, cur_mx, cur_my)
  if not C.BUILDER_FORWARD_BIAS then return { x = cur_mx, y = cur_my } end
  local skip
  if C.BUILDER_TRIP_LIMIT and C.BUILDER_ENEMY_TANK_KEEPOUT
     and not (state.goal and state.goal.kind == "pill_place") then
    local KO = require("builder_keepout")
    skip = function(x, y) return KO.refused(state, info, x, y) end
  end
  local x, y, idx, man, eta, own, ahd = M.slow_build_pick(state, world, info, now, cur_mx, cur_my, skip)
  local key = (y * 256 + x) * 4 + idx
  if state._sbf_key ~= key then
    state._sbf_key = key
    print2(string.format("SLOW_BUILD_FWD t=%d pick=(%d,%d) idx=%d man=%d eta=%d%s",
      now, x, y, idx, math.floor(man + 0.5), math.floor(eta + 0.5),
      own and string.format(" own=%d ahd=%d", math.floor(own + 0.5), math.floor(ahd + 0.5)) or ""))
  end
  return { x = x, y = y }
end

-- -------------------------------------------------------------------------
-- lgm_trip: outbound walk ticks (real sim), round trip, and reachability.
--
-- The wall-shield / repair dispatch walk-time math: the C tick-by-tick LGM sim
-- with the DESTINATION blessed, so a live pill or base AT the target does not
-- self-block (the man works ON that square). Pills and bases in the PATH still
-- block -- a friendly pill between us and the spot really does stop him.
--
-- Round trip = outbound + LGM_BUILD_TIME + return. Returns nil when the
-- OUTBOUND leg is unreachable (a job the man cannot get to is not a job).
--
-- THE RETURN LEG (BUILDER_POOL_RETURN_PREDICT, 2026-09-06).
--
-- The old return leg was `out` again: a mirror image of the walk out, which is
-- the walk home only if the tank waits on the spot. It does not. By the time
-- the man has walked out and spent LGM_BUILD_TIME on the tile, a tank that is
-- driving has moved -- and the mirrored leg hides exactly the fact that
-- matters, that a forest AHEAD of the tank is a shorter errand than an equally
-- distant one BEHIND it.
--
-- So: walk the tank forward along ITS OWN PLANNED ROUTE (route_forecast, above
-- -- state.pf.path_chain, at the per-terrain speeds the engine caps it to) for
-- out + LGM_BUILD_TIME brain ticks, capped at
-- BUILDER_POOL_RETURN_PREDICT_MAX_TICKS, and walk the man BACK to the tile it
-- lands on. A straight line from heading and speed is deliberately NOT used:
-- the tank turns, and the route is the turn it has already committed to.
--
-- The blessed square for the return leg is the TARGET tile -- the man starts
-- standing on it, and for a rebuild/topup row that tile is a pillbox, whose
-- man-speed is 0 (brain_pathfinder.c lgm_man_speed[12]); without the bless the
-- sim would refuse to move him on tick 1 and every repair row in the pool
-- would read `unreachable`. lgmTravelTicksCore clears the bless the moment he
-- steps off it, so nothing else in the walk is softened.
--
-- FALLBACKS, in order, each naming itself on the row:
--   no usable route (an idle or stationary tank, or a chain left over from an
--     abandoned goal)                                   -> the tank's own tile
--   the predicted tile is off the map, or the man cannot stand on it (water,
--     building, live pill -- the walk sim's own speed table)
--                                                       -> the tank's own tile
--   the return walk sim reports stuck / unreachable     -> the tank's own tile
-- Falling back to the tank's tile makes the return leg the outbound leg
-- mirrored, i.e. exactly the old number -- so a fallback is never a refusal,
-- only a loss of information, and the row still competes.
--
-- Returns out_ticks, trip, det -- det carrying every number the chips print:
--   { build, back, pred_mx, pred_my, src = "route"/"same"/"off", horizon,
--     route_i, route_n, route_t, fallback = <why> or nil }
-- With the flag off, det.back == out_ticks and det.pred_mx is nil, so
-- trip is exactly 2 x out + LGM_BUILD_TIME, as it always was.
-- -------------------------------------------------------------------------

-- Man-walkable terrain, mirroring brain_pathfinder.c lgm_man_speed[] > 0:
-- building(0), river(1), halfbuilding(8), deepsea(10) and pillbox(12) are the
-- five the man cannot stand on. Kept as a table rather than a speed lookup
-- because the only question here is walkable / not.
local MAN_WALKABLE = {
  [C.T_SWAMP] = true, [C.T_CRATER] = true, [C.T_ROAD] = true,
  [C.T_FOREST] = true, [C.T_RUBBLE] = true, [C.T_GRASS] = true,
  [C.T_BOAT] = true, [C.T_REFBASE] = true, [C.T_UNKNOWN] = true,
}

-- -------------------------------------------------------------------------
-- chase_back (C.BUILDER_POOL_RETURN_PREDICT_CHASE, 2026-12-08, Andrew): the
-- walk back is a CHASE, not a walk to where the tank was. Arena fwd_bias
-- M2A s1 t=2154: farm (118,128), tank going east on grass (MAP_SPEED 12)
-- from (119,126), man on grass (MAN_SPEED 16). The old back leg walked him
-- to (121,126), where the tank was at out + build (57 ticks); the tank had
-- driven on, and he caught it at (132,126): out 287 ticks, not 113.
-- The tank keeps driving the forecast route while he walks back. It is
-- paced only while it pulls away (steering.lgm_chase_pace, LGM_PACE_ONLY_
-- CHASING): while the tank is not slower than the man, its speed is capped
-- at max(1, floor(0.7 x his speed)), the same cap steering.lua uses
-- (tank_pace = floor(lgm_speed_cap * 0.7), ~line 6505; lgm_speed_cap is the
-- MAN_SPEED of the man's square). Not paced where steering would not pace:
-- escape_water, rescue_lgm, a walled-in man, and a capture within
-- CAPTURE_PICKUP_TILES (CAPTURE_FULL_SPEED; steering.capture_far_out).
-- Model, from R = out + build (the man starts back): he walks STRAIGHT at
-- the meeting point, the way the game walks him at the tank, at the mean
-- speed of the old back leg (256 x tiles from the job to the tank's square
-- at R / back0 ticks, so a walk out of forest is slow). The tank is at its
-- forecast spot at R and drives on along the route at MAP_SPEED of each
-- square, paced as above when it is not slower than him. The meeting point
-- is the first route point P where his straight walk to P takes no longer
-- than the tank takes to get there (found per route square: the gap shrinks
-- along a square once he gains, then a bisection). Past the route end (or
-- the BUILDER_POOL_RETURN_PREDICT_MAX_TICKS horizon) the tank stops there:
-- back = the later of his walk to it and its arrival.
-- M2A s1 t=2154: back0 57, back 232 on (132,126); he walked 231. M1 s1
-- t=2846: back0 31, back 65; he walked 82.
-- Returns back (ticks from R), how ("caught" / "end"), and the square.
local CHASE_PACE_FRAC = 0.7   -- steering.lua: tank_pace = floor(cap * 0.7); not a new number
local function chase_paced(state, x, y)
  local g = state.goal
  local k = g and g.kind
  if k == "escape_water" or k == "rescue_lgm" then return false end
  if C.LGM_WALLED_KILL and state.lgm_walled then return false end
  if C.CAPTURE_FULL_SPEED and (k == "capture_pill" or k == "capture_base") then
    local far = C.CAPTURE_PICKUP_FIRST and g.mx and g.my
                and not (g.sea or g.reposition or g._for_take or g.kill_grab
                         or state._pt2_lock or state.lgm_stranded or state.lgm_walled)
    if far then
      local dx, dy = g.mx - x, g.my - y
      far = math.sqrt(dx * dx + dy * dy) > (C.CAPTURE_PICKUP_TILES or 10)
    end
    if not far then return false end
  end
  return true
end
local function chase_back(state, fc, k, R, back0, mx, my)
  local n = fc.n
  -- Route distances from point k (WU).
  local D = { [k] = 0 }
  for j = k + 1, n do
    local dx, dy = fc.x[j] - fc.x[j - 1], fc.y[j] - fc.y[j - 1]
    D[j] = D[j - 1] + 256 * math.sqrt(dx * dx + dy * dy)
  end
  -- The tank at R: on segment tj (tj .. tj + 1), st WU past k.
  local tj, st = k, 0
  while tj < n and fc.t[tj + 1] <= R do tj = tj + 1 end
  if tj >= n then
    tj, st = n, D[n]
  else
    local t0, t1 = fc.t[tj], fc.t[tj + 1]
    st = D[tj] + (D[tj + 1] - D[tj]) * math.max(0, (R - t0) / (t1 - t0))
  end
  -- His speed: the old back leg's mean.
  local ax, ay = fc.x[k] - mx, fc.y[k] - my
  local d0 = math.sqrt(ax * ax + ay * ay)
  local vm = (back0 > 0 and d0 > 0) and 256 * d0 / back0
             or C.MAN_SPEED_BLESSED
  -- His straight-walk time to the route spot s WU past k, on segment j.
  local function walk(j, s)
    local f = (j < n and D[j + 1] > D[j]) and (s - D[j]) / (D[j + 1] - D[j]) or 0
    local px = fc.x[j] + (j < n and (fc.x[j + 1] - fc.x[j]) * f or 0)
    local py = fc.y[j] + (j < n and (fc.y[j + 1] - fc.y[j]) * f or 0)
    local dx, dy = px - mx, py - my
    return 256 * math.sqrt(dx * dx + dy * dy) / vm
  end
  local t = 0                       -- ticks since R, the tank at st
  local j0 = tj
  for j = j0, n - 1 do
    local s0 = (j == j0) and st or D[j]
    local tt = U.ttype(fc.x[j + 1], fc.y[j + 1])
    local vt = C.MAP_SPEED[tt] or 0
    if vt > 0 and vt >= vm and chase_paced(state, fc.x[j + 1], fc.y[j + 1]) then
      vt = math.max(1, math.floor(vm * CHASE_PACE_FRAC))
    end
    if vt <= 0 then break end       -- the tank stops here
    local s1 = D[j + 1]
    local t1 = t + (s1 - s0) / vt
    if walk(j, s0) <= t then return t, "caught", fc.x[j], fc.y[j] end
    if walk(j, s1) <= t1 then
      local lo, hi = s0, s1         -- walk > tank time at lo, <= at hi
      for _ = 1, 16 do
        local mid = 0.5 * (lo + hi)
        if walk(j, mid) <= t + (mid - s0) / vt then hi = mid else lo = mid end
      end
      local back = t + (hi - s0) / vt
      local cj = ((hi - D[j]) * 2 >= (s1 - D[j])) and j + 1 or j
      return back, "caught", fc.x[cj], fc.y[cj]
    end
    t, tj = t1, j + 1
  end
  -- The tank stops at route point tj (the end, or ground it cannot drive).
  return math.max(walk(tj, D[tj]), t), "end", fc.x[tj], fc.y[tj]
end
M._chase_back = chase_back   -- unit tests

function M.lgm_trip(state, info, mx, my)
  local tmx = bit.rshift(info.tankx, 8)
  local tmy = bit.rshift(info.tanky, 8)
  local build_t = C.LGM_BUILD_TIME or 20
  local near = C.BUILDER_POOL_GRASS_TICKS_PER_TILE or 16
  local out
  if math.abs(mx - tmx) + math.abs(my - tmy) <= 1 then
    out = near
  else
    out = cpf_lgm_travel_ticks_map(tmx, tmy, mx, my, mx, my,
                                   C.BUILDER_POOL_LGM_MAX_TICKS or 2000,
                                   C.BUILDER_POOL_LGM_STUCK_TICKS or 150)
    -- The walk above starts the man on the CENTRE of the tank's square. The
    -- engine puts him down at the tank's own world position, moved 16 WU
    -- toward the job (lgm.c lgmApplyStartOffset, danger.lgm_start_pos). The
    -- walk is a greedy straight line with a per-axis slide, so near a pocket
    -- in the buildings the start point inside the square decides whether he
    -- gets through. 20261204_221649 bot1 t=8322-8349: tank on (113,112), job
    -- (117,121). From the centre he walked into the crater (115,115) with
    -- buildings south and east and stuck; from where the engine puts him
    -- down he arrived in about 204 ticks. So before calling the job
    -- unreachable, walk it again from the real start. A walk that already
    -- succeeded keeps its number.
    -- C.LGM_TRIP_REAL_START false (MAST / KEEL): no second walk (old rule).
    if C.LGM_TRIP_REAL_START and (out == nil or out < 0)
       and type(cpf_lgm_travel_ticks) == "function" then
      local sx, sy = danger.lgm_start_pos(info, mx, my)
      out = cpf_lgm_travel_ticks(sx, sy, mx * 256 + 128, my * 256 + 128,
                                 mx, my,
                                 C.BUILDER_POOL_LGM_MAX_TICKS or 2000,
                                 C.BUILDER_POOL_LGM_STUCK_TICKS or 150)
    end
    if out == nil or out < 0 then return nil end
    if out == 0 then out = near end
  end

  if not C.BUILDER_POOL_RETURN_PREDICT then
    return out, 2 * out + build_t,
           { build = build_t, back = out, src = "off" }
  end

  local horizon = out + build_t
  local hmax = C.BUILDER_POOL_RETURN_PREDICT_MAX_TICKS or 400
  if horizon > hmax then horizon = hmax end
  local det = { build = build_t, back = out, src = "same", horizon = horizon }

  local pmx, pmy = tmx, tmy
  local fc = route_forecast(state, info)
  if not fc then
    det.fallback = (state._bp_route and state._bp_route.why) or "no_route"
  else
    -- The furthest waypoint reachable inside the horizon. The profile rises
    -- monotonically in t, so a forward scan is exact; it is at most
    -- MAX_TICKS / (256/16) ~ 25 entries long by construction.
    local k = 1
    for i = 2, fc.n do
      if fc.t[i] <= horizon then k = i else break end
    end
    det.route_i, det.route_n, det.route_t = k, fc.n, fc.t[k]
    local cx, cy = fc.x[k], fc.y[k]
    -- The walkability tests run in the SAME ORDER on every path through here,
    -- k == 1 included. U.ttype is a terrain DETECTOR (it primes terrain_prev
    -- and can push a tile into changes.terrain), so skipping the call on a
    -- branch would give that branch a different brain state -- the 2026-09-06
    -- identity bug in miniature.
    local walkable = U.in_map(cx, cy) and MAN_WALKABLE[U.ttype(cx, cy)]
    if not walkable then
      det.fallback = U.in_map(cx, cy) and "unwalkable" or "off_map"
    elseif k == 1 then
      -- The route exists, but the tank cannot clear its own tile inside the
      -- horizon (slow ground, or a very short errand). The same answer as no
      -- prediction, and worth naming rather than reading back as "no route".
      det.fallback = "horizon_too_short"
    else
      pmx, pmy, det.src = cx, cy, "route"
    end
  end

  if pmx == tmx and pmy == tmy then
    -- The tank is predicted to still be on its own tile (or we fell back to
    -- it): the return leg IS the outbound leg reversed, which is the old
    -- number, and there is no second walk sim to pay for.
    det.src = "same"
    det.back = out
    -- CHASE: a route that has not left the tank's square by R still moves
    -- on while he walks back (horizon_too_short only; every other fallback
    -- has no usable route).
    if C.BUILDER_POOL_RETURN_PREDICT_CHASE and fc and det.fallback == "horizon_too_short" then
      local cb, how, cx, cy = chase_back(state, fc, det.route_i, horizon, out, mx, my)
      det.back_meet, det.chase, det.chase_x, det.chase_y = out, how, cx, cy
      det.back = math.floor(cb + 0.5)
      return out, out + build_t + det.back, det
    end
    return out, out + build_t + out, det
  end

  local back
  if math.abs(mx - pmx) + math.abs(my - pmy) <= 1 then
    back = near
  else
    back = cpf_lgm_travel_ticks_map(mx, my, pmx, pmy, mx, my,
                                    C.BUILDER_POOL_LGM_MAX_TICKS or 2000,
                                    C.BUILDER_POOL_LGM_STUCK_TICKS or 150)
    if back == nil or back < 0 then
      -- He cannot get from the job to where the tank is heading. That is not
      -- a reason to refuse the job -- the outbound leg is the one that has to
      -- be real -- so fall back to the mirrored leg and say so.
      det.fallback = "back_unreachable"
      det.src = "same"
      det.back = out
      return out, out + build_t + out, det
    end
    if back == 0 then back = near end
  end
  det.back = back
  det.pred_mx, det.pred_my = pmx, pmy
  if C.BUILDER_POOL_RETURN_PREDICT_CHASE then
    local cb, how, cx, cy = chase_back(state, fc, det.route_i, horizon, back, mx, my)
    det.back_meet, det.chase, det.chase_x, det.chase_y = back, how, cx, cy
    back = math.floor(cb + 0.5)
    det.back = back
  end
  return out, out + build_t + back, det
end

-- -------------------------------------------------------------------------
-- Ally claims.
--
-- Wire format on the existing /info extra channel, beside `lgmd`:
--     bpj = "TTXXYYCCCCEEEE"   (hex)
--       TT   job type    (BUILDER_POOL_CLAIM_TYPES)
--       XX   target mx
--       YY   target my
--       CCCC claim tick, low 16 bits
--       EEEE remaining ETA ticks at send time
--     bpj = "-"                no claim (explicit, because /info extra MERGES
--                              into receiver slots and a dropped key lingers)
--
-- Arbitration is deterministic and uses NO wall clock: an earlier claim tick
-- wins; a same-tick race breaks to the LOWER player number, the same rule the
-- blitz commander and the standoff-spot picker already use. Claim tick is sent
-- modulo 65536, so comparisons are done on the wrapped value with a half-range
-- guard -- 65536 ticks is 22 minutes of game, far longer than
-- BUILDER_POOL_CLAIM_MAX_AGE, so a wrap can never be mistaken for "older".
-- -------------------------------------------------------------------------
local function tick16(t) return bit.band(t or 0, 0xFFFF) end

-- Ordered "is their claim older than ours" on wrapped ticks.
local function claim_earlier(theirs, ours)
  local d = bit.band(ours - theirs, 0xFFFF)
  return d > 0 and d < 32768
end

function M.claim_advert(state, now)
  local job = state._bp_job
  if not job then return "-" end
  local left = (job.claim_eta_tick or now) - now
  if left < 0 then left = 0 elseif left > 65535 then left = 65535 end
  local s = string.format("%02X%02X%02X%04X%04X",
    bit.band(TYPE_RANK[job.type] or 0, 0xFF),
    bit.band(job.mx or 0, 0xFF), bit.band(job.my or 0, 0xFF),
    tick16(job.claim_tick), left)
  -- C.BUILDER_REPAIR_CLAIM_SHARE: a repair claim also says WHEN our builder
  -- reaches the pill (AAAA, arrival tick low 16 bits). Off, or a farm job:
  -- the old 14 chars, byte for byte.
  if C.BUILDER_REPAIR_CLAIM_SHARE and job.type ~= "farm" then
    s = s .. string.format("%04X", tick16(job.arrive_tick or job.claim_eta_tick or now))
  end
  return s
end

-- Parse one ally's bpj advert. Returns mx, my, type_rank, claim_tick16, eta,
-- and arrive_tick16 (nil when the advert carries no arrival).
local function parse_claim(s)
  if not s or s == "-" or #s < 14 then return nil end
  local tt = tonumber(string.sub(s, 1, 2), 16)
  local mx = tonumber(string.sub(s, 3, 4), 16)
  local my = tonumber(string.sub(s, 5, 6), 16)
  local ct = tonumber(string.sub(s, 7, 10), 16)
  local et = tonumber(string.sub(s, 11, 14), 16)
  if not (tt and mx and my and ct and et) then return nil end
  local at = (#s >= 18) and tonumber(string.sub(s, 15, 18), 16) or nil
  return mx, my, tt, ct, et, at
end
M.parse_claim = parse_claim

-- The old claim-tick rule for one ally claim: earlier claim wins; same tick
-- breaks to the LOWER player number.
local function claim_tick_wins(pn, cct, info, our_tick)
  if cct == tick16(our_tick) then
    return pn < (info.player_number or 0)
  end
  return claim_earlier(cct, our_tick)
end

-- Is an ALLY claiming this tile, and does their claim beat ours?
-- `our_tick` is the tick WE would claim at (now, for a fresh dispatch; the
-- job's own claim_tick when defending a claim we already hold).
-- Returns nil when the tile is free to us, else { pn, eta, ctick }.
function M.ally_claim_on(state, info, mx, my, now, our_tick)
  local best = nil
  for pn, slot in ally_state.iter_active(now, C.BUILDER_POOL_CLAIM_MAX_AGE or 1750) do
    if pn ~= info.player_number then
      local h = slot.info
      local cmx, cmy, _ctt, cct, cet = parse_claim(h and h.bpj)
      if cmx and cmx == mx and cmy == my then
        if claim_tick_wins(pn, cct, info, our_tick) then
          local age = now - (slot.last_tick or now)
          local eta = cet - age
          if eta < 0 then eta = 0 end
          if not best or pn < best.pn then
            best = { pn = pn, eta = eta, ctick = cct }
          end
        end
      end
    end
  end
  return best
end

-- -------------------------------------------------------------------------
-- Repair claims by ARRIVAL (C.BUILDER_REPAIR_CLAIM_SHARE).
--
-- The rule: an ally has sent (or is sending) its builder to repair this pill.
-- We do not send ours when the ally's builder reaches the pill at the same
-- tick or earlier than ours would. We may send ours when it would get there
-- strictly earlier.
--
-- Our arrival: now + row.out_ticks, the pool's own outbound walk (the C walk
-- sim from the tank). The ally's arrival: the AAAA tick on its bpj, which is
-- the same number on its side -- dispatch tick + out_ticks, then now + the
-- remaining walk while its builder walks out, frozen at the tick he first
-- stands on the pill. Ticks are the shared engine tick, as the claim tick
-- already is; both go over the wire as low 16 bits and are compared with the
-- same half-range guard.
--
-- Expiry: a claim whose arrival tick is more than BUILDER_POOL_JOB_MAX_TICKS
-- in the past is ignored. The claimant's own job record is dropped at
-- dispatch + JOB_MAX_TICKS at the latest, and arrival is never before
-- dispatch, so by then the claim cannot be live. The slot age
-- (BUILDER_POOL_CLAIM_MAX_AGE) still applies on top, as for every claim.
--
-- An ally whose advert has no AAAA (KEEL, or an older brain) is judged by the
-- old claim-tick rule, so a mixed team still never doubles up.
--
-- Returns nil when we may send, else { pn, eta, ctick, arrive, ours, by }.
-- -------------------------------------------------------------------------
local function signed16(d)
  d = bit.band(d, 0xFFFF)
  if d >= 32768 then d = d - 65536 end
  return d
end

-- Log one yield/go verdict per (pill, ally, ally claim), not per tick.
local function log_claim_verdict(state, now, row, pn, cct, verdict, ally_abs, ours)
  if BRAIN_DEBUG_MODE then
    state._rc_verdict = state._rc_verdict or {}
    local k = string.format("%d:%d:%d:%d", row.mx, row.my, pn, cct)
    if state._rc_verdict[k] ~= verdict then
      state._rc_verdict[k] = verdict
      if verdict == "yield" then
        print2(string.format(
          "REPAIR_CLAIM_YIELD t=%d pill=(%d,%d) ours=%d ally=%d allyplayer=%d"
          .. " job=%s%s -- player %d's builder gets there first or at the"
          .. " same tick; ours stays home",
          now, row.mx, row.my, ours, ally_abs, pn, tostring(row.type),
          row.quick and " quick=1" or "", pn))
      elseif verdict == "go" then
        print2(string.format(
          "REPAIR_CLAIM_GO t=%d pill=(%d,%d) ours=%d ally=%d allyplayer=%d"
          .. " job=%s%s -- ours gets there %d ticks earlier, so the claim"
          .. " does not hold ours back",
          now, row.mx, row.my, ours, ally_abs, pn, tostring(row.type),
          row.quick and " quick=1" or "", ally_abs - ours))
      else
        print2(string.format(
          "REPAIR_CLAIM_EXPIRED t=%d pill=(%d,%d) ally=%d allyplayer=%d"
          .. " -- more than %d ticks after its arrival tick; ignored",
          now, row.mx, row.my, ally_abs, pn, C.BUILDER_POOL_JOB_MAX_TICKS or 900))
      end
    end
  end
end

function M.ally_repair_claim(state, info, row, now)
  local best = nil
  local ours = row.out_ticks and (now + row.out_ticks) or nil
  local max_after = C.BUILDER_POOL_JOB_MAX_TICKS or 900
  for pn, slot in ally_state.iter_active(now, C.BUILDER_POOL_CLAIM_MAX_AGE or 1750) do
    if pn ~= info.player_number then
      local h = slot.info
      local cmx, cmy, _ctt, cct, cet, cat = parse_claim(h and h.bpj)
      if cmx and cmx == row.mx and cmy == row.my then
        local age = now - (slot.last_tick or now)
        local eta = cet - age
        if eta < 0 then eta = 0 end
        local yield, ally_abs, by = false, nil, "claim_tick"
        if cat and ours then
          by = "arrive"
          ally_abs = now + signed16(cat - now)
          if now - ally_abs > max_after then
            log_claim_verdict(state, now, row, pn, cct, "expired", ally_abs, ours)
          elseif ally_abs <= ours then
            yield = true
            log_claim_verdict(state, now, row, pn, cct, "yield", ally_abs, ours)
          else
            log_claim_verdict(state, now, row, pn, cct, "go", ally_abs, ours)
          end
        else
          yield = claim_tick_wins(pn, cct, info, now)
        end
        if yield and (not best or pn < best.pn) then
          best = { pn = pn, eta = eta, ctick = cct, arrive = ally_abs,
                   ours = ours, by = by }
        end
      end
    end
  end
  return best
end

-- REPAIR_CLAIM_RX: one line when an ally's repair claim first shows up (a new
-- claim tick or tile from that player). Read-only; debug logging only.
function M.log_claims_rx(state, info, now)
  if BRAIN_DEBUG_MODE then
    if not C.BUILDER_REPAIR_CLAIM_SHARE then return end
    state._rc_rx = state._rc_rx or {}
    for pn, slot in ally_state.iter_active(now, C.BUILDER_POOL_CLAIM_MAX_AGE or 1750) do
      if pn ~= info.player_number then
        local h = slot.info
        local cmx, cmy, ctt, cct, cet, cat = parse_claim(h and h.bpj)
        local k = cmx and cat and string.format("%d:%d:%d", cmx, cmy, cct) or nil
        if k and state._rc_rx[pn] ~= k then
          print2(string.format(
            "REPAIR_CLAIM_RX t=%d pill=(%d,%d) arrive=%d player=%d type=%d"
            .. " claim=t%d eta=%dt",
            now, cmx, cmy, now + signed16(cat - now), pn, ctt, cct, cet))
        end
        state._rc_rx[pn] = k
      end
    end
  end
end

-- -------------------------------------------------------------------------
-- Ally CAPTURE guard.
--
-- The bpj claim above arbitrates who REPAIRS a pill. It has nothing to say
-- about the other way a corpse can already be spoken for: an ally driving over
-- to SCOOP it. Rebuilding that corpse turns it into a live friendly pill --
-- undriveable -- so the ally's trip and the kill that made the corpse are both
-- thrown away, and our four trees bought the team nothing.
--
-- The advert is the ordinary /info state slate, which allies send on every goal
-- change (plus a 30 s heartbeat):
--     goal=capture_pill|pill_place   target=<pill id>
-- and, when the goal carries no object id, `mx`/`my` instead -- init.lua only
-- spends the bytes on the tile when nothing else identifies the target (the
-- _need_mxmy gate). So: match on the id when the advert has one, on the tile
-- when it does not. A repositioning capture carries BOTH, and either match is
-- the same pill.
--
-- ENDING THE BLOCK. set_info replaces an ally's slate wholesale, so the slot
-- always holds its LATEST advert and nothing else. A move-on is therefore
-- simply "the slot no longer names this pill", which ends the block on the tick
-- the new advert lands, at any age. The TTL is only for the ally that stops
-- talking at all (dead, kicked, removed): see the note on
-- BUILDER_POOL_ALLY_CAPTURE_TTL in constants.lua for why it is measured on
-- last_tick rather than state_tick.
--
-- Returns nil when nobody is coming for the tile, else { pn, age } for the
-- LOWEST-numbered ally that is (deterministic, like every other tie-break here).
-- -------------------------------------------------------------------------
function M.ally_capture_on(state, info, mx, my, pill_id, now)
  if not C.BUILDER_POOL_ALLY_CAPTURE_GUARD then return nil end
  local kinds = C.BUILDER_POOL_ALLY_CAPTURE_GOALS
                or { capture_pill = true, pill_place = true }
  local ttl = C.BUILDER_POOL_ALLY_CAPTURE_TTL or 175
  local self_pn = info and info.player_number
  local best = nil
  -- No max_age on the iterator: the TTL below is the age test, and it is a
  -- tighter one than SQUAD_ALLY_MAX_AGE. iter_active still short-circuits when
  -- no slot has ever been heard from.
  for pn, slot in ally_state.iter_active(now, nil) do
    if pn ~= self_pn and (not best or pn < best.pn) then
      local h = slot.info
      if h and kinds[h.goal] then
        local matched = false
        local tid = tonumber(h.target)
        if tid and pill_id and tid == pill_id then
          matched = true
        else
          local amx, amy = tonumber(h.mx), tonumber(h.my)
          if amx and amy and amx == mx and amy == my then matched = true end
        end
        if matched then
          local age = now - (slot.last_tick or now)
          if age <= ttl then best = { pn = pn, age = age } end
        end
      end
    end
  end
  return best
end

-- One debug line per (pill, ally) TRANSITION, not per tick: the block itself
-- lives on the row's reject string (and therefore on the panel and BP_DENY),
-- and a 350-tick block would otherwise be 350 identical lines. Keyed on the
-- tile and the ally, so a hand-off from one ally to another re-prints.
-- The WHOLE body sits inside `if BRAIN_DEBUG_MODE`, not behind an early
-- `return`, so lua_strip's --strip-block leaves opt/ with an empty stub rather
-- than a hollowed-out if/else full of dead locals (which is what the early
-- return produced -- see the "lua_strip eats else branches" note in the
-- release checklist). Nothing outside this function reads _bp_acap_seen.
local function log_ally_capture(state, now, mx, my, id, ac)
  if BRAIN_DEBUG_MODE then
    state._bp_acap_seen = state._bp_acap_seen or {}
    local k = my * 256 + mx
    local want = ac and ac.pn or nil
    local prev = state._bp_acap_seen[k]
    if prev ~= want then
      state._bp_acap_seen[k] = want
      local ttl = C.BUILDER_POOL_ALLY_CAPTURE_TTL or 175
      if ac then
        print2(string.format(
          "BP_ALLY_CAPTURE t=%d pill#%s@(%d,%d) BLOCKED by p%d (advert %dt old,"
          .. " ttl %dt) -- rebuilding it would make their scoop impossible",
          now, tostring(id), mx, my, ac.pn, ac.age, ttl))
      else
        -- The two ways a block ends look identical on the row and are NOT the
        -- same event, so the release line has to say which one happened:
        -- `silent` is how long the ex-blocker has been quiet (>= ttl means the
        -- expiry fired) and `their_goal` is what its slate says NOW (anything
        -- but capture_pill/pill_place on this pill means it moved on, whatever
        -- its age).
        local slot = prev and ally_state.get(prev)
        print2(string.format(
          "BP_ALLY_CAPTURE t=%d pill#%s@(%d,%d) RELEASED (was p%s) silent=%dt"
          .. " ttl=%dt their_goal=%s their_target=%s",
          now, tostring(id), mx, my, tostring(prev),
          slot and (now - (slot.last_tick or now)) or -1, ttl,
          prev and ally_state.get_key(prev, "goal") or "-",
          prev and ally_state.get_key(prev, "target") or "-"))
      end
    end
  end
end

-- -------------------------------------------------------------------------
-- Tree reserve: never spend below what the active/imminent goal needs.
--
-- Four parts, summed:
--   base   TREE_RESERVE, the standing float every other spender respects;
--   pills  ONE placement's worth (PILL_PLACE_TREE_COST), and only while a pill
--          is actually aboard -- see below;
--   goal   b.need_trees, what set_mode declared for THIS goal (the take's wall
--          shields, the placement's 4, the sea plan's 21);
--   sea    the LIVE sea plan's trees_need, which stays spoken for even while
--          another goal briefly wins the tank pool.
--
-- WHY THE PILL COMPONENT IS FLAT, NOT 4 x CARRIED.
-- It used to be PILL_PLACE_TREE_COST per carried pill, uncapped, on the
-- road_tree_reserve argument that an errand must never eat the wood needed to
-- deploy EVERY pill in the tank. That is the wrong horizon for the tank's own
-- wood: getting ONE pill out is the priority, the next one triggers its own
-- gather, and ambient farming usually covers it. Uncapped, it starved the tank
-- of its own jobs -- 20260903_105448 bot2 stood beside three damaged friendly
-- pills for 20 minutes with 21 trees while the reserve read
-- base 4 + pills 16 + sea 21 = 41 and refused a ONE-tree repair.
--
-- This is NOT builder.road_tree_reserve, deliberately, and the difference is
-- the point: that one adds "trees to repair the worst-damaged nearby friendly
-- pill", because its job is to stop a LUXURY ROAD eating repair wood. Reusing
-- it here would reserve a repair's wood against that very repair -- the pool's
-- top-up row would be refused for lack of the wood it is holding back for
-- itself. (Requiring builder.lua would also be a cycle: goals.lua requires
-- builder, builder requires this module.)
--
-- Returns reserve, base, pills, goal, sea.
-- -------------------------------------------------------------------------
function M.tree_reserve(state, info, b)
  local base  = C.TREE_RESERVE or 4
  local pills = ((info.carried_pills or 0) > 0)
                and (C.PILL_PLACE_TREE_COST or 4) or 0
  local goal_need = (b and b.need_trees) or 0
  local sea = 0
  local sg = state._sea_live and state._sea_live.sea
  if sg and not sg.done then sea = sg.trees_need or 0 end
  local extra = C.BUILDER_POOL_TREE_RESERVE_EXTRA or 0
  return base + pills + goal_need + sea + extra, base, pills, goal_need, sea
end

-- C.BUILDER_DEAD_REBUILD_NO_BASE_RESERVE: one line per dead pill each time
-- its reserve numbers change (have / need / full / used), not per tick.
-- Same BRAIN_DEBUG_MODE wrapping as log_ally_capture, for lua_strip.
local function log_dead_rebuild_reserve(state, now, row, have, need, full, used)
  if BRAIN_DEBUG_MODE then
    state._bp_dead_res_seen = state._bp_dead_res_seen or {}
    local k = row.my * 256 + row.mx
    local v = have * 1000000 + need * 10000 + full * 100 + used
    if state._bp_dead_res_seen[k] ~= v then
      state._bp_dead_res_seen[k] = v
      print2(string.format(
        "BP_DEAD_REBUILD_RESERVE t=%d pill#%s@(%d,%d) have=%d need=%d"
        .. " reserve_full=%d reserve_used=%d (base %d dropped) -> %s",
        now, tostring(row.id), row.mx, row.my, have, need, full, used,
        full - used, (have - used) >= need and "pass" or "still_short"))
    end
  end
end

-- -------------------------------------------------------------------------
-- Eligibility: the POOL-WIDE half.
--
-- Everything here is true or false for the whole tick regardless of which
-- candidate is asking, so it is computed once. The per-candidate half
-- (leash, trees, ally claim, path safety, reserve-vs-trip) lives in score_row
-- because each of those needs the row's own numbers.
--
-- The two halves are reported SEPARATELY on the detail table (d.mode_ok /
-- d.mode_reason and d.fire_ok / d.fire_reason) as well as combined, because a
-- seeded job waives exactly one of them: the tank's own repair goal is allowed
-- to own the man (that is what seeding means), but nothing is allowed to walk
-- him out through a live barrage. Collapsing them into one flag waived both,
-- and a defend->repair handoff would have sent him while shells were landing
-- on the tank he was stepping out of.
--
-- Returns ok(bool), reason(string or nil), and a detail table for the panel.
-- Reasons, in the order they are tested:
--   mode_owned (<mode>)          a goal has spoken for the man
--   fire_exchange:<substate>     shells are flying; his risky moments are the
--                                two ends of the trip, and both are here
--   under_fire(<age>t)           the TANK took a hit / has one inbound within
--                                BUILDER_POOL_UNDER_FIRE_TICKS
-- -------------------------------------------------------------------------
function M.eligibility(state, world, info, now)
  local b = state.builder
  local goal = state.goal or {}
  local mode = (b and b.mode) or "none"
  local sub  = goal.substate
  local d = { mode = mode, substate = sub, goal = goal.kind or "none" }

  -- 1. Mode. Idle-ish modes are free. "suppressed" is the interesting one: it
  --    covers both "we are in a fight" and "we are driving to a fight", and
  --    only the substate can tell them apart. Everything else (gather,
  --    wall_shield, place_pill, sea_*, base_shield) is a goal-tied WORKING
  --    mode -- the man is already spoken for.
  d.mode_ok, d.mode_reason = true, nil
  local idle = (C.BUILDER_POOL_IDLE_MODES or {})[mode]
  -- C.BUILDER_POOL_PLACE_NODISPATCH_IDLE: a placement that is not sending
  -- the man this tick (builder.set_mode set b.place_nodispatch) does not
  -- own him yet.
  if not idle and mode == "place_pill_strategic"
     and C.BUILDER_POOL_PLACE_NODISPATCH_IDLE and b and b.place_nodispatch then
    idle = true
    d.place_nodispatch_idle = true
  end
  if not idle then
    if mode ~= "suppressed" then
      d.mode_ok, d.mode_reason = false, string.format("mode_owned (%s)", mode)
    else
      local cls = sub and (C.BUILDER_POOL_SUBSTATE_CLASS or {})[sub] or nil
      d.class = cls
      if cls == "fire" and C.BUILDER_SEND_CERTAIN_DEATH_ONLY then
        -- Shells flying either way is not a refusal: the winner asks
        -- danger.lgm_certain_death before it goes.
        d.fire_exchange_waived = sub
      elseif cls == "fire" then
        d.mode_ok, d.mode_reason = false, string.format("fire_exchange:%s", sub)
      elseif cls ~= "travel" then
        -- No substate at all: a defender parked and watching is the plan's
        -- "defend-watch" travel class. A defender with goal.repair was NOT --
        -- that one FEEDS the pool (seed_job) rather than competing with it.
        --
        -- ...which read the pool-WIDE gate off the seed, and that is the
        -- 2026-09-06 bug: the seeded row waives this gate for itself, so the
        -- only rows the exclusion ever stopped were the row's COMPETITORS.
        -- (t=67922: a 1-hp seeded top-up made the pool `mode_owned
        -- (suppressed/defend_pill)`, and a 5-hp repair ten tiles off never got
        -- to bid.) Under BUILDER_POOL_SEEDED_COMPETES the mode gate therefore
        -- reads exactly as it would have if the goal had not seeded at all.
        local travel_goal = (C.BUILDER_POOL_TRAVEL_GOALS or {})[goal.kind]
                            and (C.BUILDER_POOL_SEEDED_COMPETES
                                 or not goal.repair)
        if not travel_goal then
          d.mode_ok = false
          d.mode_reason = string.format("mode_owned (%s%s)", mode,
            sub and ("/" .. sub) or (goal.kind and ("/" .. goal.kind) or ""))
        else
          d.class = "travel"
        end
      end
    end
  end

  -- 2. Under fire. NOT perc.under_fire (a single-tick "the danger field here
  --    is non-zero"), which is both too eager and too blind: it is true all
  --    through a quiet standoff and false in the gap between two shells that
  --    are both aimed at us. danger.tank_fire_age is the sustained clock --
  --    armour actually dropped, or a hostile shell's closest approach lands
  --    inside SWERVE_HIT_RADIUS_WU of us.
  local age, why = danger.tank_fire_age(state, now)
  d.fire_age = age
  d.fire_why = why
  local quiet = C.BUILDER_POOL_UNDER_FIRE_TICKS or 100
  d.fire_ok, d.fire_reason = true, nil
  if age ~= nil and age < quiet then
    if C.BUILDER_SEND_CERTAIN_DEATH_ONLY then
      -- The fire clock is not a refusal: the winner asks
      -- danger.lgm_certain_death before it goes.
      d.under_fire_waived = age
    else
      d.fire_ok, d.fire_reason = false, string.format("under_fire(%dt)", age)
    end
  end

  -- 3. Spike pair (spike.lua, C.FOCUS_SPIKE_PAIR): the first spike landed
  --    and the second trip is due, so the man waits for it. False with the
  --    pair rule off.
  if spike.second_pending(state) then
    d.spike_wait = true
    return false, "spike_pair_second", d
  end
  if not d.mode_ok then return false, d.mode_reason, d end
  if not d.fire_ok then return false, d.fire_reason, d end
  return true, nil, d
end

-- -------------------------------------------------------------------------
-- Discovery.
--
-- Dead and damaged friendly OR ALLIED pills within the leash, plus up to FOUR
-- opportunistic farm tiles -- the nearest forest in each 90-degree wedge
-- (BUILDER_POOL_FARM_SECTORS; see the block at the bottom of this function).
-- The dead-pill test mirrors filter_repair_pill's
-- REPAIR_DEAD_FILTER discovery -- 0 HP, on the ground, not blocked, not the
-- tile we are capturing / repositioning -- because the two must agree about
-- which corpses are worth wood. It differs on ONE point, deliberately:
-- filter_repair_pill refuses to rebuild a corpse capture_pill could just pick
-- up (rebuilding makes it un-grabbable and wastes the kill). The pool does
-- not, because the pool exists for the case where the tank is NOT going to go
-- and get it -- that is the whole incident. A corpse the tank has actually
-- committed to collecting is still refused, by the our_target guard below --
-- and one an ALLY has committed to collecting by the ally_capture guard in
-- score_row (2026-09-05: our_target only ever looked at OUR OWN goal, so we
-- happily rebuilt a corpse a teammate was two seconds from scooping).
--
-- Pills between LEASH and 2xLEASH are collected too, as out_of_leash REJECT
-- rows: the panel should show that we can SEE the job and say why the man is
-- not going (the tank goal repair_pill is what relocates for those).
-- -------------------------------------------------------------------------
-- The friendly_fire refusal's stay window (2026-11-24, Andrew: "push the
-- limit"; the same rule as quick_repair's Rule 2). The refusal holds for
-- REPAIR_FRIENDLY_FIRE_REJECT_TICKS after the last friendly shell seen near
-- the pill. For a DEAD pill it counts only when that hold still runs when the
-- builder arrives (send + walk): shells fly over a dead pill, so the shells
-- seen while he still walks do not meet him on the square. perception.lua
-- stamps only live pills, so a dead pill's stamp is from before it died. A
-- live pill keeps the plain refusal (the team shoots it to move it).
-- run_c8 beside_e: the blocker died at 637 with a stamp of 636; the hold ran
-- to 686, and the walk was 85 ticks, so the builder would arrive at 723.
-- The waiver also needs the quick repair's own send checks to pass for this
-- pill and this arrival (QR.dead_pill_send_ok: lgm_certain_death on the
-- walk, tank_clear, Rule 2 in the stay window). The hold was the only shell
-- test an ordinary discovery row had: run_c11 beside_n / beside_s waived it
-- alone and sent the builder into a pill's shells that met the blocker on
-- the tick he rebuilt it. With no take, or a failed check, the hold stays.
-- walk: the walk ticks when the caller has them, else QR.walk_ticks.
-- Returns the reason, or nil; the second value is the waive record (or, on
-- a hold kept by a failed check, the check record).
local function friendly_fire_hold(state, world, info, p, fs_tick, walk)
  local now = state.tick or 0
  local hold_end = fs_tick + (C.REPAIR_FRIENDLY_FIRE_REJECT_TICKS or 50)
  if now >= hold_end then return nil end
  if (p.health or 0) > 0 or not info then return "friendly_fire" end
  walk = walk or QR.walk_ticks(info, p.mx, p.my)
  if not walk then return "friendly_fire" end
  local wa, wb = QR.stay_window(now + QR.lag_d(state) + walk)
  if hold_end >= wa then return "friendly_fire" end
  local ok, why = QR.dead_pill_send_ok(state, world, info, now, p, walk)
  local rec = { stamp = fs_tick, hold_end = hold_end, wa = wa, wb = wb, why = why }
  if not ok then return "friendly_fire", rec end
  return nil, rec
end

local function pill_blocked(state, p, skip_take, info, walk, world)
  if C.PILL_REPAIR_OFF then return "repair_off" end
  if state.blocked then
    local bk = U.mkey(p.mx, p.my)
    if state.blocked[bk] and (state.tick or 0) < state.blocked[bk] then return "blocked" end
  end
  if state._repos_guard then
    local gu = state._repos_guard[p.my * 256 + p.mx]
    if gu and (state.tick or 0) < gu then return "repos" end
  end
  -- Take-blocker guard, but ALIVE pills only. _in_use means "the team declared
  -- this pill a blocker for a pill take", and topping up a healthy blocker
  -- mid-take is a trip the take did not ask for. A DEAD one is the opposite
  -- case and is the incident this whole module exists for: bot2's own blocker
  -- p15 died to return fire at t=21471, and four trees would have made it a
  -- live friendly pill again -- restoring the shield the take is relying on
  -- AND denying the corpse to the enemy driver who took it 190 ticks later.
  -- skip_take: the quick repair (C.QUICK_REPAIR_ON_TAKE) inside its window.
  if p._in_use and (p.health or 0) > 0 and not skip_take then return "take_blocker" end
  -- C.QUICK_REPAIR_SKIP_OWN_FIRE: the quick row reads the stamp that leaves
  -- out our own tank's shells on their way to the take target
  -- (perception.lua). Ally shells and our other shells still count.
  local fs_tick = p._friendly_shot_tick
  if skip_take and C.QUICK_REPAIR_SKIP_OWN_FIRE then fs_tick = p._friendly_shot_other_tick end
  if fs_tick then
    local ff, rec = friendly_fire_hold(state, world, info, p, fs_tick, walk)
    if rec and BRAIN_DEBUG_MODE then
      local key = string.format("%d:%d:%d:%s", p.mx, p.my, fs_tick, tostring(rec.why))
      state._bp_ff_waive_log = state._bp_ff_waive_log or {}
      if state._bp_ff_waive_log[skip_take and 1 or 0] ~= key then
        state._bp_ff_waive_log[skip_take and 1 or 0] = key
        print2(string.format(
          "%s t=%d pill=(%d,%d) hp=0 row=%s friendly shell stamp=%d hold_end=%d"
          .. " < arrive: window=%d..%d quick_checks=%s%s",
          ff and "BP_FF_KEEP" or "BP_FF_WAIVE",
          state.tick or 0, p.mx, p.my, skip_take and "quick" or "discovery",
          rec.stamp, rec.hold_end, rec.wa, rec.wb, tostring(rec.why),
          ff and " (hold kept)" or " (dead pill, shells fly over it)"))
      end
    end
    if ff then return ff end
  end
  local g = state.goal
  if g and (g.kind == "capture_pill" or g.kind == "pill_place")
     and g.mx == p.mx and g.my == p.my then
    return "our_target"
  end
  -- HUMAN_REPAIR_HOLD: a human team-mate stands by a pill that was just shot
  -- down, with no enemy about. They may want it dead, to move it.
  if C.HUMAN_REPAIR_HOLD
     and require("human_intent").repair_hold(state, info, p, state.tick or 0) then
    return "human_hold"
  end
  return nil
end

-- The topup minimum (missing hp) for an ordinary discovered row:
-- BUILDER_POOL_TOPUP_MIN_MISSING_SMALL under REPAIR_SMALL_TOPUP, else
-- BUILDER_POOL_TOPUP_MIN_MISSING. discover and builder_can_repair both read
-- it, so the pool-5 hand-off and the pool agree on what the pool will take.
-- The small minimum applies only with a human ally (U.human_ally_boost).
function M.topup_min_missing(info)
  if C.REPAIR_SMALL_TOPUP and U.human_ally_boost(info) then
    return C.BUILDER_POOL_TOPUP_MIN_MISSING_SMALL or 2
  end
  return C.BUILDER_POOL_TOPUP_MIN_MISSING or 4
end

function M.discover(state, world, info)
  local tmx = bit.rshift(info.tankx, 8)
  local tmy = bit.rshift(info.tanky, 8)
  local leash = C.BUILDER_POOL_LEASH or 8      -- the FARM row's reach
  local rleash = M.repair_leash()              -- rebuild/topup reach (11)
  local out = {}
  local maxhp = C.PILLS_MAX_HEALTH or 15
  for pid, p in pairs(world.pills or {}) do
    -- ALLIED counts, not just friendly. The engine's pillsRepairPos has no
    -- ownership test at all -- wood plus a man standing on the tile is the
    -- whole rule -- and an ally's chewed-up pill on our side of the line
    -- denies the enemy exactly as much ground as one of ours. It is also the
    -- premise of the plan's arbitration section: "five allies must not all
    -- repair the same pill" only arises because an allied pill is a candidate
    -- for every one of them. The bpj claim is what keeps that from happening.
    if (p.owner == "friendly" or p.owner == "allied")
       and not p.in_tank and not p.carrier then
      local d = M.leash_dist(tmx, tmy, p.mx, p.my)
      -- Spike care (spike.lua): a spike pill tops up from
      -- SPIKE_REPAIR_MIN_MISSING hp and reaches SPIKE_REPAIR_LEASH tiles.
      -- nil with C.SPIKE_REPAIR_PRIORITY off: the rows are the old ones.
      local spk = spike.care_at(state, p.mx, p.my, state.tick or 0)
      local pleash = spk and math.max(rleash, C.SPIKE_REPAIR_LEASH) or rleash
      local tmin = spk and C.SPIKE_REPAIR_MIN_MISSING
                   or M.topup_min_missing(info)
      if d <= pleash * 2 then
        local hp = p.health or 0
        local kind, need
        if hp <= 0 then
          kind, need = "rebuild", C.BUILDER_POOL_TREES_REBUILD or 4
        elseif (maxhp - hp) >= tmin then
          kind, need = "topup", math.max(C.BUILDER_POOL_TREES_TOPUP or 1,
                        math.ceil((maxhp - hp) / (C.PILL_REPAIR_AMOUNT or 4)))
        end
        if kind then
          local blk = pill_blocked(state, p, nil, info, nil, world)
          out[#out + 1] = {
            type = kind, id = pid, mx = p.mx, my = p.my,
            dist = d, hp = hp, missing = maxhp - hp, own = p.owner,
            trees_need = need,
            leash = pleash,                   -- the reach THIS row was measured against
            hard = blk,                       -- discovery-level refusal, shown as REJECT
            out_of_leash = (d > pleash) or nil,
            spike = spk and true or nil,      -- spike care: + SPIKE_REPAIR_BONUS
            spike_t = spk and spk.t or nil,
            spike_src = spk and spk.src or nil,
          }
        end
      end
    end
  end
  -- FARM ROWS: the nearest forest in each of four 90-degree wedges centred on
  -- N, E, S and W (BUILDER_POOL_FARM_SECTORS = 4), so up to four rows. They
  -- compete on the ordinary farm score -- no new term -- and the point is the
  -- TRIP: the engine's LGM does not pathfind, it walks a straight line and
  -- gets stuck, so the nearest forest is regularly one the man cannot reach
  -- (or scrapes to slowly) while a clear one a tile further out in another
  -- direction was never offered at all. Four directions, and let the trip cost
  -- decide.
  --
  -- WEDGE BOUNDARIES are the 45-degree diagonals: |dx| > |dy| is E or W,
  -- |dy| > |dx| is N or S. The diagonal itself (|dx| == |dy|, the tank's own
  -- tile included) goes to the VERTICAL wedge -- S when dy > 0, N otherwise --
  -- which is arbitrary but fixed, and fixed is the whole requirement: the same
  -- tile must land in the same wedge on every tick of every run.
  --
  -- BUILDER_POOL_FARM_SECTORS = 1 is the pre-2026-09-06 single row, and is
  -- byte-identical to it on purpose: the scan order (dy outer, dx inner, both
  -- ascending), the U.ttype call on every tile of the square (which is a
  -- terrain-change DETECTOR, so the set of tiles it touches is part of the
  -- brain's state), the distance metric and the tile-key tie-break are all
  -- untouched -- with one bucket every tile lands in it and the same forest
  -- wins.
  --
  -- Still gated on TREE_OPPORTUNISTIC_MAX: at 20 trees or more there are no
  -- farm rows at all, four wedges or one.
  if (info.trees or 0) < (C.TREE_OPPORTUNISTIC_MAX or 20) then
    local nw = (C.BUILDER_POOL_FARM_SECTORS == 4) and 4 or 1
    local best_d = { math.huge, math.huge, math.huge, math.huge }
    local best_x = { nil, nil, nil, nil }
    local best_y = { nil, nil, nil, nil }
    for dy = -leash, leash do
      for dx = -leash, leash do
        local fx, fy = tmx + dx, tmy + dy
        if U.in_map(fx, fy) and U.ttype(fx, fy) == C.T_FOREST then
          local d = U.rdist(tmx, tmy, fx, fy)
          local w = 1
          if nw > 1 then
            local ax = dx < 0 and -dx or dx
            local ay = dy < 0 and -dy or dy
            if ax > ay then       w = (dx > 0) and WEDGE_E or WEDGE_W
            else                  w = (dy > 0) and WEDGE_S or WEDGE_N end
          end
          -- Deterministic: nearest wins, ties by tile key.
          if d < best_d[w] or (d == best_d[w] and best_y[w]
                               and (fy * 256 + fx)
                                   < (best_y[w] * 256 + best_x[w])) then
            best_d[w], best_x[w], best_y[w] = d, fx, fy
          end
        end
      end
    end
    for w = 1, nw do
      if best_x[w] then
        out[#out + 1] = { type = "farm", id = -(best_y[w] * 256 + best_x[w]),
                          mx = best_x[w], my = best_y[w], dist = best_d[w],
                          leash = leash,
                          wedge = (nw > 1) and WEDGE_NAME[w] or "all",
                          trees_need = C.BUILDER_POOL_TREES_FARM or 0 }
      end
    end
  end
  return out
end

-- -------------------------------------------------------------------------
-- Scoring, and the per-candidate half of the eligibility stack.
--
-- TWO formulas now, chosen by BUILDER_POOL_REPAIR_LINEAR (see the long note in
-- constants.lua). The FARM row is unaffected by the flag and always uses the
-- old one.
--
--   repair, linear (rebuild/topup, the default since 2026-09-05):
--     score = REPAIR_HP_W x missing_hp - REPAIR_TRIP_W x round_trip_ticks
--     Damage and walking time, nothing else: no base constant, no front clock,
--     no threat term. missing_hp is 15 for a corpse, so the row runs
--     120 (a 4-hp top-up) .. 450 (a rebuild).
--
--   everything else (farm always; repair rows under preset=keel):
--     value = BASE[type] (+ TOPUP_PER_HP x missing | + FARM_URGENCY) (+ front clock)
--     cost  = TRIP_W x round_trip_ticks + DANGER_W x threat_at_target
--     score = value - cost
--
-- The front clock is deliberately absent from FARM: a forest is not going
-- anywhere and nobody can steal it, which is exactly why rebuild outranks farm
-- always -- the 200-vs-15 base gap is wider than any trip term inside the
-- leash can close. (Under the linear formula the same thing is true with more
-- room: 450 against a farm ceiling of 159.)
--
-- Leaves every chip the pool-grid row prints on the row itself; M.row_formula
-- assembles them into the short||long pair on the panel's cold path, so every
-- number on the row stays reproducible from the chips on that row.
-- -------------------------------------------------------------------------
-- The three legs of the trip, onto the row, so out{} / build{} / back{} /
-- pred{} are readable straight back off it by score_terms, row_formula and the
-- BP_* print lines without any of them re-deriving anything. One copy, called
-- from both formula branches, because a leg that appeared on one and not the
-- other would make half the pool's rows un-hand-checkable.
function M.set_trip_legs(row, out_ticks, det)
  if not det then
    row.build_ticks, row.back_ticks = nil, nil
    row.pred_mx, row.pred_my, row.pred_src = nil, nil, nil
    row.pred_why, row.pred_horizon = nil, nil
    row.pred_route_i, row.pred_route_n, row.pred_route_t = nil, nil, nil
    row.back_meet, row.chase, row.chase_x, row.chase_y = nil, nil, nil, nil
    return
  end
  row.build_ticks  = det.build
  row.back_ticks   = det.back
  row.pred_mx      = det.pred_mx
  row.pred_my      = det.pred_my
  row.pred_src     = det.src
  row.pred_why     = det.fallback
  row.pred_horizon = det.horizon
  row.pred_route_i = det.route_i
  row.pred_route_n = det.route_n
  row.pred_route_t = det.route_t
  row.back_meet    = det.back_meet
  row.chase        = det.chase
  row.chase_x, row.chase_y = det.chase_x, det.chase_y
end

-- -------------------------------------------------------------------------
-- goal_weight / apply_goal_weight — BUILDER_POOL_GOAL_PILL_BONUS.
--
-- The row whose pill IS the tank goal's target gets its finished score
-- multiplied by the bonus (1.2 by default; 1.0 under preset=keel, where the
-- same pill was first by SEEDING instead). Matched on the goal's target_id,
-- which is the pill id in world.pills and therefore the same number discovery
-- puts on row.id -- never on the tile, because a hold tile beside the pill is
-- a defend goal's own mx/my and would match nothing.
--
-- Applied AFTER the linear/legacy arithmetic and BEFORE the MIN_SCORE bar and
-- the ordering, so it is simply part of the row's score everywhere downstream.
-- The pre-bonus number is kept on row.raw_score because the printed chips have
-- to let a reader recompute the final one (M.score_terms).
--
-- The multiply is deliberate on negative rows too: 1.2 x "not worth the walk"
-- is further from the bar, not closer to it.
--
-- A HUMAN'S PING (BUILDER_POOL_PING_PILL_BONUS, 2.0): a bot that took a
-- human's defend ping order on one of our pills (state._repair_ping, set and
-- ended in orders.lua) weights that pill the same way, whatever its goal is.  When
-- both apply the LARGER one is used, never the product.  The second return
-- value names which one it was ("goal" / "ping") for the goal_w segment.
function M.goal_weight(state, row)
  if row.type == "farm" then return 1.0, nil end
  local w, src = 1.0, nil
  local gb = C.BUILDER_POOL_GOAL_PILL_BONUS or 1.0
  local g = state.goal
  if gb ~= 1.0 and g and g.target_id
     and (g.kind == "defend_pill" or g.kind == "repair_pill")
     and row.id == g.target_id then
    w, src = gb, "goal"
  end
  local pb = C.BUILDER_POOL_PING_PILL_BONUS or 1.0
  local rp = state._repair_ping
  if pb ~= 1.0 and rp and rp.tid == row.id and pb > w then
    w, src = pb, "ping"
  end
  return w, src
end

local function apply_goal_weight(state, row, info)
  -- A FORCED row (PING_DEFEND_REPAIR) is not weighted: its score gets the
  -- flat PING_DEFEND_REPAIR_BONUS instead (M.apply_force_bonus), and one
  -- adjustment per row keeps the printed chain a two-step sum.
  if row.forced then
    row.goal_w, row.goal_src, row.ping_by, row.ping_until = 1.0, nil, nil, nil
    row.raw_score, row.goal_kind, row.boost_w = nil, nil, nil
    return
  end
  local w, src = M.goal_weight(state, row)
  row.goal_w = w
  row.goal_src = src
  -- REPAIR_BOOST: x REPAIR_BOOST_BUILDER_MULT on every topup / rebuild row,
  -- on top of the goal / ping weight, only with a human ally
  -- (U.human_ally_boost). row.boost_w is nil when it is off.
  local bw = 1.0
  if C.REPAIR_BOOST and row.type ~= "farm" and U.human_ally_boost(info) then
    bw = C.REPAIR_BOOST_BUILDER_MULT or 1.2
  end
  row.boost_w = (bw ~= 1.0) and bw or nil
  -- The ping's sender and end tick, for the goal_w segment (row_formula has
  -- no state to read them from).
  local rp = (src == "ping") and state._repair_ping or nil
  row.ping_by    = rp and rp.sender or nil
  row.ping_until = rp and rp.until_tick or nil
  -- Never on the no-route sentinel: -1e9 is an ordering device, not a score,
  -- and scaling it would print arithmetic nobody can check.
  if (w ~= 1.0 or bw ~= 1.0) and row.trip then
    row.raw_score = row.score
    row.score = row.score * w * bw
    -- Which goal claimed it, for the panel's goal_w segment. A plain field,
    -- not a debug-only one: the cold-path formula builder reads it back.
    row.goal_kind = state.goal and state.goal.kind or nil
  else
    row.raw_score, row.goal_kind = nil, nil
  end
end

-- Spike care bonus: + SPIKE_REPAIR_BONUS on a spike pill's rebuild/topup
-- row, after the goal weight (row.spike_pre = the score before it). Not on a
-- forced row (its own flat bonus follows) or the no-route sentinel.
local function apply_spike(state, row, now)
  row.spike_pre, row.spike_bonus = nil, nil
  if not row.spike or row.type == "farm" or row.forced or not row.trip then return end
  row.spike_pre = row.score
  row.spike_bonus = C.SPIKE_REPAIR_BONUS
  row.score = row.score + row.spike_bonus
  -- One line per (tile, type, hp), not one per tick.
  state._spk_log = state._spk_log or {}
  local k = row.my * 256 + row.mx
  local lk = string.format("%s:%d", row.type, row.hp or 0)
  if state._spk_log[k] ~= lk then
    state._spk_log[k] = lk
    print2(string.format(
      "SPIKE_CARE t=%d bonus %s p#%s@(%d,%d) hp=%d/%d bp_score{%.0f} = pre_spike{%.0f} + spike_care{%.0f} src=%s landed t=%s care left %dt topup_min=%d leash=%d",
      now, row.type, tostring(row.id), row.mx, row.my, row.hp or 0,
      C.PILLS_MAX_HEALTH or 15, row.score, row.spike_pre, row.spike_bonus,
      tostring(row.spike_src), tostring(row.spike_t),
      C.SPIKE_CARE_TICKS - (now - (row.spike_t or now)),
      C.SPIKE_REPAIR_MIN_MISSING, row.leash or 0))
  end
end

function M.score_row(state, world, info, now, row, ctx)
  local FMAX = C.BUILDER_POOL_FRONT_MAX_TILES or 12
  -- front_dist is still MEASURED for every row: BP_DISPATCH prints it and the
  -- panel shows it, and "how close to the line was this job" stays a useful
  -- thing to read back off a recording even when it no longer scores.
  local fd = M.front_distance(state, row.mx, row.my)
  row.front_dist = fd
  local linear = (C.BUILDER_POOL_REPAIR_LINEAR and row.type ~= "farm") or false
  row.linear = linear or nil
  row.leash = row.leash or (linear and M.repair_leash() or (C.BUILDER_POOL_LEASH or 8))

  if linear then
    -- Damage x weight, and nothing else on the value side.
    local hp_w = C.BUILDER_POOL_REPAIR_HP_W or 30
    local missing = row.missing or 0
    row.v_hp_w = hp_w
    row.value  = hp_w * missing
    row.v_base, row.v_hp, row.v_front = 0, row.value, 0

    local out_ticks, trip, det = M.lgm_trip(state, info, row.mx, row.my)
    row.out_ticks, row.trip = out_ticks, trip
    M.set_trip_legs(row, out_ticks, det)
    -- threat.at is still SAMPLED (the panel prints it, and a reader asking
    -- "was it dangerous?" should be able to see) but it is not in the score.
    row.danger = threat.at(row.mx, row.my) or 0
    if trip then
      row.c_trip   = (C.BUILDER_POOL_REPAIR_TRIP_W or 0.25) * trip
      row.c_danger = 0
      row.score    = row.value - row.c_trip
    else
      row.c_trip, row.c_danger, row.score = 0, 0, -1e9
    end
    apply_goal_weight(state, row, info)
    apply_spike(state, row, now)
    return M.gate_row(state, world, info, now, row, ctx)
  end

  local front_term = 0
  if row.type ~= "farm" then
    front_term = (C.BUILDER_POOL_FRONT_URGENCY or 120)
                 * math.max(0, (FMAX - fd)) / FMAX
  end
  local base
  local hp_term = 0
  if row.type == "rebuild" then
    base = C.BUILDER_POOL_VALUE_REBUILD or 200
  elseif row.type == "topup" then
    base = C.BUILDER_POOL_VALUE_TOPUP or 60
    hp_term = (C.BUILDER_POOL_TOPUP_PER_HP or 6) * (row.missing or 0)
  else
    base = C.BUILDER_POOL_VALUE_FARM or 15
    -- Short of wood is itself the reason to send him. Capped by construction
    -- below VALUE_REBUILD so a corpse always outranks a forest (see the
    -- BUILDER_POOL_FARM_* note in constants.lua). Carried on the hp_term slot
    -- so the printed chips still add up to `value`.
    local low = C.BUILDER_POOL_FARM_LOW_TREES or 12
    hp_term = (C.BUILDER_POOL_FARM_URGENCY or 12)
              * math.max(0, low - (info.trees or 0))
  end
  row.value = base + hp_term + front_term
  row.v_base, row.v_hp, row.v_front = base, hp_term, front_term

  local out_ticks, trip, det = M.lgm_trip(state, info, row.mx, row.my)
  row.out_ticks, row.trip = out_ticks, trip
  M.set_trip_legs(row, out_ticks, det)
  local dgr = threat.at(row.mx, row.my) or 0
  row.danger = dgr
  -- C.BUILDER_FORWARD_BIAS: a forest ahead of the tank costs less trip, one
  -- behind it more (M.farm_fwd_factor). row.fwd stays nil with the knob off.
  if row.type == "farm" and C.BUILDER_FORWARD_BIAS then
    row.fwd, row.fwd_deg, row.fwd_src = M.farm_fwd_factor(state, info, now, row.mx, row.my)
    -- M.farm_block_fwd's square (row.blk_x/y = the row it steps from): one
    -- more x BUILDER_FORWARD_FARM_AHEAD, the step being ahead of that row.
    if row.blk_x then row.fwd = row.fwd * (C.BUILDER_FORWARD_FARM_AHEAD or 0.7) end
  end
  if trip then
    row.c_trip   = (C.BUILDER_POOL_TRIP_W or 0.5) * trip
    if row.fwd then row.c_trip = row.c_trip * row.fwd end
    row.c_danger = (C.BUILDER_POOL_DANGER_W or 1.5) * dgr
    row.score = row.value - row.c_trip - row.c_danger
  else
    row.c_trip, row.c_danger, row.score = 0, 0, -1e9
  end

  apply_goal_weight(state, row, info)
  apply_spike(state, row, now)
  return M.gate_row(state, world, info, now, row, ctx)
end

-- -------------------------------------------------------------------------
-- The per-candidate half of the eligibility stack, shared by both formulas.
--
-- Split out of score_row when the linear repair formula arrived: the two
-- formulas differ ONLY in how the number is arrived at, and every gate below
-- applies to both. One copy, so a gate can never be added to one path and
-- forgotten on the other.
-- -------------------------------------------------------------------------
function M.gate_row(state, world, info, now, row, ctx)
  local trip = row.trip
  -- ── per-candidate eligibility, in cost order (cheap tests first) ──────
  local reject = row.hard and ("discovery:" .. row.hard) or nil
  if not reject and row.out_of_leash then
    reject = string.format("out_of_leash (%.1f > %d)", row.dist,
                           row.leash or C.BUILDER_POOL_LEASH or 8)
  end
  if not reject and not trip then reject = "unreachable" end
  -- The reserve THIS row is held to. C.BUILDER_DEAD_REBUILD_NO_BASE_RESERVE:
  -- a rebuild of a DEAD friendly/allied pill drops the base TREE_RESERVE part
  -- (ctx.r_base; only the ordinary ctx carries it -- the seed, quick and
  -- forced contexts already reserve 0). The pills / goal / sea parts still
  -- count. The base part is the wood kept back for jobs like this one.
  local reserve = ctx.reserve or 0
  local r_drop = 0
  if C.BUILDER_DEAD_REBUILD_NO_BASE_RESERVE and row.type == "rebuild"
     and (row.hp or 0) <= 0
     and (row.own == "friendly" or row.own == "allied")
     and (ctx.r_base or 0) > 0 then
    r_drop = math.min(ctx.r_base, reserve)
    reserve = reserve - r_drop
  end
  -- C.BUILDER_PILL_REPAIR_NO_TREE_RESERVE: a job that restores one of our
  -- pills (rebuild or top-up of a friendly/allied pill) is what the tree
  -- reserve keeps wood FOR, so no part of the reserve may refuse it. The
  -- row still needs its own trees_need (have >= need).
  local r_all = false
  if C.BUILDER_PILL_REPAIR_NO_TREE_RESERVE
     and (row.type == "rebuild" or row.type == "topup")
     and (row.own == "friendly" or row.own == "allied")
     and reserve > 0 then
    r_drop = r_drop + reserve
    reserve = 0
    r_all = true
  end
  row.r_drop = r_drop > 0 and r_drop or nil
  row.r_drop_all = r_all or nil
  if not reject then
    local have = info.trees or 0
    local need = row.trees_need or 0
    if r_drop > 0 then
      log_dead_rebuild_reserve(state, now, row, have, need, ctx.reserve, reserve)
    end
    if row.forced == "repair" and have < need then
      -- The forced repair asks for its own one tree and nothing more; with
      -- none, ping_force's step is "harvest" and a farm row goes first.
      reject = string.format("no_wood(have %d < need %d)", have, need)
    elseif row.type ~= "farm" and (have - reserve) < need then
      reject = string.format("tree_reserve(%d,%d,%d)", reserve, have, need)
    end
  end
  if not reject then
    if C.BUILDER_REPAIR_CLAIM_SHARE and row.type ~= "farm" then
      -- Repair rows (normal, seeded, forced and quick alike) by ARRIVAL.
      local ac = M.ally_repair_claim(state, info, row, now)
      if ac then
        row.ally = ac
        if ac.by == "arrive" then
          reject = string.format("ally_repairing (p%d arrives t%d <= ours t%d)",
                                 ac.pn, ac.arrive, ac.ours)
        else
          reject = string.format("ally_repairing (p%d eta %dt)", ac.pn, ac.eta)
        end
        -- The ticks in the reason move as the builders walk; keep BP_DENY to
        -- one line per ally.
        row.reject_key = string.format("ally_repairing:p%d", ac.pn)
      end
    else
      local ac = M.ally_claim_on(state, info, row.mx, row.my, now, now)
      if ac then
        row.ally = ac
        reject = string.format("ally_repairing (p%d eta %dt)", ac.pn, ac.eta)
      end
    end
  end
  -- An ally is coming to SCOOP this corpse (not to repair it). Rebuild only --
  -- a top-up leaves the pill alive either way, so it cannot spoil a pickup, and
  -- a farm row has no pill at all.
  if row.type == "rebuild" then
    local acap = M.ally_capture_on(state, info, row.mx, row.my, row.id, now)
    log_ally_capture(state, now, row.mx, row.my, row.id, acap)
    if acap and not reject then
      row.ally_capture = acap
      reject = string.format("ally_capturing (p%d, %dt)", acap.pn, acap.age)
      -- BP_DENY is edge-triggered on the reject STRING, and this one carries an
      -- age that moves every tick -- which would make a 350-tick block 350 deny
      -- lines. Give the deny key an age-free form of the same reason.
      row.reject_key = string.format("ally_capturing:p%d", acap.pn)
    end
  end
  -- Pool-wide reasons are applied to the row LAST so a row that would also
  -- have failed on its own merits names its own reason first (a row rejected
  -- for "no wood" should not read "mode_owned" -- fixing the mode would not
  -- make it go).
  if not reject and not ctx.ok then reject = ctx.reason end
  -- C.BUILDER_NO_IDLE_FARM_UNDER_FIRE: a farm row is an idle harvest, so it
  -- waits out the fire once the tank holds the minimum. ctx.not_idle is the
  -- ping-forced harvest, which is step 1 of a repair the human ordered.
  if not reject and row.type == "farm" and not ctx.not_idle then
    local fage, fmin = danger.idle_farm_blocked(state, info, now)
    if fage then
      reject = string.format("idle_farm_under_fire(%dt, trees %d >= %d)",
                             fage, info.trees or 0, fmin)
      row.reject_key = "idle_farm_under_fire"
    end
  end
  -- C.ALLY_READY_NO_FARM: an ally attacks the pill with us: no tree harvest
  -- until the pill is dead or the take ends (ally_ready.lua).
  if not reject and row.type == "farm" and not ctx.not_idle
     and require("ally_ready").no_farm(state, world, now) then
    reject = "ally_ready_no_farm"
    row.reject_key = "ally_ready_no_farm"
  end
  -- C.CAPTURE_KEEP_BUILDER: next to the dead pill on capture_pill (a team
  -- pill only with an enemy tank in gun range) a farm row
  -- waits (unless trees < one pill), so the pool picks another job instead
  -- of a farm that builder.decide would refuse (capture_keep_builder.lua).
  if not reject and C.CAPTURE_KEEP_BUILDER and row.type == "farm" then
    local ckb = require("capture_keep_builder").pool_reject(state, info, now, row, world)
    if ckb then
      reject = ckb
      row.reject_key = "capture_keep_builder"
    end
  end
  -- C.FARM_EN_ROUTE_ONLY: a pill take before its standoff (plan_position,
  -- approach) farms only en route: a farm row is a tree ahead on the nav
  -- path whose trip meets the tank on the way (farm_en_route.pool_reject).
  -- farm_en_route_on: the pool's reserve farm sent him to wood behind the
  -- tank while plan_position held the tank for him.
  if not reject and C.FARM_EN_ROUTE_ONLY and row.type == "farm" then
    local fr = require("farm_en_route").pool_reject(state, info, row.mx, row.my)
    if fr then
      reject = fr
      row.reject_key = "farm_en_route"
    end
  end
  -- C.CAPTURE_FREE_NO_BUILDER_TRIPS: no new trip of any kind on a free
  -- capture (capture_keep_builder.free_trip_block).
  if not reject and C.CAPTURE_FREE_NO_BUILDER_TRIPS then
    local fb = require("capture_keep_builder").free_trip_block(state, info)
    -- CAPTURE_FREE_TRIP_REPAIR_HP (Andrew, 2026-12-22, j40 t=52: the #7
    -- topup at hp 3 waited ~100 ticks for the #5 pickup): a topup of a
    -- friendly pill at or below this hp is a worthwhile repair, so it goes.
    local low_hp = C.CAPTURE_FREE_TRIP_REPAIR_HP or 0
    if fb and low_hp > 0 and row.type == "topup" and (row.hp or 99) <= low_hp then
      row.free_exempt = "repair_low_hp"
      fb = nil
    end
    if fb then
      reject = fb
      row.reject_key = "capture_free_no_trips"
    end
  end
  if not reject and ctx.reserve_eta then
    local need_t = (trip or 0) + (C.BUILDER_POOL_RESERVE_MARGIN or 40)
    if need_t > ctx.reserve_eta then
      reject = string.format("reserve(%d < trip %d)", ctx.reserve_eta, need_t)
    end
  end
  -- Most expensive test last: the danger sample along the walk.
  --
  -- Andrew 2026-09-05: no path safety for repairs; more safety checks to come
  -- later. Under the linear formula a rebuild/topup is scored on damage and
  -- trip time only, and it is REFUSED only by tree_reserve, ally_repairing,
  -- ally_capturing, mode_owned, fire_exchange, under_fire, the reserve ETA,
  -- out_of_leash, unreachable and MIN_SCORE. The walk's danger sample is not
  -- one of them any more -- send the man. The FARM row keeps the gate (wood is
  -- never worth walking into a shell for), and so does every repair row under
  -- preset=keel.
  local skip_path = row.linear and true or false
  row.path_gate = not skip_path
  -- BUILDER_SEND_CERTAIN_DEATH_ONLY: the danger sample is a fire check, so
  -- it is off; the winner asks danger.lgm_certain_death instead.
  if C.BUILDER_SEND_CERTAIN_DEATH_ONLY then skip_path = true end
  if not reject and not skip_path then
    if not danger.lgm_path_safe_enhanced(info, row.mx, row.my,
           C.BUILDER_POOL_PATH_DANGER or C.LGM_DANGER_MED, now, world) then
      reject = "path_unsafe"
    end
  end
  -- ctx.waive_min: the PING_DEFEND_REPAIR force (the forced repair row, and
  -- the farm rows while its step is "harvest"). The human's order is the
  -- reason to go; "not worth the man's time" does not apply to it.
  if not reject and not ctx.waive_min
     and row.score < (C.BUILDER_POOL_MIN_SCORE or 20) then
    reject = string.format("below_min_score(%.0f < %d)", row.score,
                           C.BUILDER_POOL_MIN_SCORE or 20)
  end
  -- C.QUICK_REPAIR_NO_NEGATIVE_SCORE (2026-12-14, hvm11 g02 bot0 brain
  -- 44904): the quick row waives MIN_SCORE, but a score below 0 (a 1-hp
  -- top-up worth less than its walk) does not send the builder.
  if not reject and row.quick and C.QUICK_REPAIR_NO_NEGATIVE_SCORE
     and row.score < 0 then
    reject = string.format("quick_negative_score(%.0f < 0)", row.score)
  end
  row.reject = reject

  -- The two inputs the formula needs that live on `info`/`ctx` rather than on
  -- the row.  Everything else it prints is already a row field, so the string
  -- can be rebuilt later from the row alone.
  row.f_trees   = info.trees or 0
  row.f_reserve = reserve
  -- Where the tank stood when this row's legs were measured. On the row for
  -- the same reason as the two above: pred{} is only hand-checkable if the
  -- START of the extrapolation is on the row beside its heading and speed.
  row.f_tankx   = info.tankx
  row.f_tanky   = info.tanky
  return row
end

-- score_terms (the one-line term breakdown, hand-checkable on its own) and
-- its leg / goal / force chips live in pool_render.lua, with the rest of the
-- pool panel text, so BP_DISPATCH, BP_DENY and the panel row print the SAME
-- arithmetic.
-- Adds PING_DEFEND_REPAIR_BONUS to a forced row's finished score. Never on
-- the no-route sentinel (-1e9 is an ordering device, not a score).
function M.apply_force_bonus(row)
  if row.trip then
    row.raw_score = row.score
    row.force_bonus = C.PING_DEFEND_REPAIR_BONUS or 1000
    row.score = row.score + row.force_bonus
  else
    row.force_bonus = nil
  end
end

M.score_terms = PR.bp_score_terms
-- The spike care chip (pre_spike{} + spike_care{}), also in pool_render.lua.
M.spike_chips = PR.bp_spike_chips

-- The pool-grid detail string for one scored row (the short chip line, "||",
-- then one "name:computation" segment per chip). Built on the panel's cold
-- path from the row alone; the text lives in pool_render.lua.
M.row_formula = PR.bp_row_formula

-- Deterministic ordering: best score, then type rank (rebuild before topup
-- before farm), then tile key. No pairs() order ever reaches this sort.
--
-- Under BUILDER_POOL_SEEDED_COMPETES (the default since 2026-09-06) a SEEDED
-- row has no sort key of its own at all -- it is ordered on its score like
-- everything else, and the tank goal's interest in its pill is expressed by
-- BUILDER_POOL_GOAL_PILL_BONUS instead, which is IN the score and printed with
-- it (bp_raw{} x goal_w{}). That is the difference the 2026-09-06 incident
-- turned on: a seeded 1-hp top-up worth -34 sorting ahead of a 5-hp repair
-- worth ~87, and closing the pool behind it.
--
-- With the knob off (preset=keel) the old key comes back: a seeded row first
-- whatever it scores, because a feeder's job outranks any side-quest by
-- construction. It was a separate sort key rather than a bonus added to the
-- score precisely because the score is PRINTED and has to stay reproducible
-- from the chips beside it: "score=1000089 (val 184 - trip 95 - danger 0)"
-- does not add up and cannot be hand-checked.
local function order_rows(rows)
  local seed_first = not C.BUILDER_POOL_SEEDED_COMPETES
  table.sort(rows, function(a, b)
    -- A FORCED row (PING_DEFEND_REPAIR) sorts ahead of everything, whatever
    -- the scores say: its bonus already puts it on top, and this key makes
    -- "100% sure" not depend on the size of the bonus. At most two rows carry
    -- it (the repair and, with no wood, the harvest); the scores order them.
    local fa, fb = a.forced and 1 or 0, b.forced and 1 or 0
    if fa ~= fb then return fa > fb end
    -- A QUICK row (C.QUICK_REPAIR_ON_TAKE) is next: its window is now.
    local qa, qb = a.quick and 1 or 0, b.quick and 1 or 0
    if qa ~= qb then return qa > qb end
    if seed_first then
      local sa, sb = a.seeded and 1 or 0, b.seeded and 1 or 0
      if sa ~= sb then return sa > sb end
    end
    if a.score ~= b.score then return a.score > b.score end
    local ra, rb = TYPE_RANK[a.type] or 9, TYPE_RANK[b.type] or 9
    if ra ~= rb then return ra < rb end
    return (a.my * 256 + a.mx) < (b.my * 256 + b.mx)
  end)
  return rows
end

-- -------------------------------------------------------------------------
-- seed_row_of / seed_tail — the seeded row on a BP_DISPATCH / BP_DENY line.
--
-- Since BUILDER_POOL_SEEDED_COMPETES the seeded row is frequently NOT the row
-- the line is about -- that IS the change -- and "the goal asked for a job and
-- something else went instead" is unreadable unless the line carries the
-- seeded row's own score and the reason it lost. When the seeded row IS the
-- subject the tail is the plain `seeded_by=` the dispatch line always had.
-- rows is an array in sort order, so the first seeded row is deterministic
-- (there is at most one seed per tick anyway).
-- -------------------------------------------------------------------------
local function seed_row_of(rows)
  for _, r in ipairs(rows) do
    if r.seeded then return r end
  end
  return nil
end

local function seed_tail(rows, subject, with_subject)
  local sr = seed_row_of(rows)
  if not sr then return "" end
  if sr == subject then
    return with_subject and (" seeded_by=" .. tostring(sr.seeded)) or ""
  end
  return string.format(
    " seed=%s@(%d,%d)/%s seed_score=%.0f seed_reject=%s",
    sr.type, sr.mx, sr.my, tostring(sr.seeded), sr.score or 0,
    tostring(sr.reject or "none"))
end

-- -------------------------------------------------------------------------
-- Active job lifecycle.
--
-- The record exists from dispatch until the man is home. Phases are read from
-- the engine's own LGM state rather than assumed:
--   outbound   he is walking and has not stood on the target tile yet
--   working    he is ON the target tile (building / repairing / chopping)
--   returning  he has been on the target and is walking again
-- The job ends when man_status returns to LGM_INTANK (after ABORT_GRACE, since
-- the engine takes a few ticks to actually move him off the hatch), or when
-- JOB_MAX_TICKS elapses -- a lost LGM must not hold the ally claim for ever.
-- -------------------------------------------------------------------------
function M.update_job(state, world, info, now)
  local job = state._bp_job
  if not job then return end
  local man_mx = bit.rshift(info.man_x or info.tankx, 8)
  local man_my = bit.rshift(info.man_y or info.tanky, 8)
  if info.man_status == C.LGM_MOVING then
    if man_mx == job.mx and man_my == job.my then
      -- The arrival tick freezes on the first tick he stands on the pill.
      if not job.reached then job.arrive_tick = now end
      job.reached = true
      job.phase = "working"
    else
      job.phase = job.reached and "returning" or "outbound"
    end
    -- ETA is measured from WHERE HE IS, and to the right place: outbound /
    -- working, that is the remaining walk to the target (what an ally needs to
    -- know -- when the pill gets fixed); returning, it is the walk home (when
    -- the man is available again). Measuring both from the tank, as a single
    -- tank->target call would, overstates the return leg by the whole outbound
    -- distance and would keep the claim alive long after the job was done.
    local left
    if job.phase == "returning" then
      left = cpf_lgm_travel_ticks_map(man_mx, man_my,
                                      bit.rshift(info.tankx, 8),
                                      bit.rshift(info.tanky, 8), 0, 0,
                                      C.BUILDER_POOL_LGM_MAX_TICKS or 2000,
                                      C.BUILDER_POOL_LGM_STUCK_TICKS or 150)
    else
      left = cpf_lgm_travel_ticks_map(man_mx, man_my, job.mx, job.my,
                                      job.mx, job.my,
                                      C.BUILDER_POOL_LGM_MAX_TICKS or 2000,
                                      C.BUILDER_POOL_LGM_STUCK_TICKS or 150)
    end
    if left == nil or left < 0 then left = 0 end
    job.eta = left
    job.claim_eta_tick = now + left
    -- Outbound, the remaining walk IS the arrival estimate (the bpj AAAA).
    if not job.reached then job.arrive_tick = now + left end
  end

  local age = now - (job.dispatch_tick or now)
  local home = info.man_status == C.LGM_INTANK
               and age > (C.BUILDER_POOL_ABORT_GRACE or 30)
  local dead = info.man_status == C.LGM_DEAD
  local timeout = age > (C.BUILDER_POOL_JOB_MAX_TICKS or 900)
  if not (home or dead or timeout) then return end

  -- Outcome from the WORLD, not from our own account of it: for a repair the
  -- question is whether the pill is friendly and has more armour than when we
  -- left, which is the only thing the errand was for.
  local outcome, detail
  if job.type == "farm" then
    local gained = (info.trees or 0) - (job.trees_at_dispatch or 0)
    outcome = gained > 0 and "ok" or "no_wood"
    detail = string.format("trees %d -> %d", job.trees_at_dispatch or -1, info.trees or -1)
  else
    local lst = world.pill_at and world.pill_at[job.my * 256 + job.mx]
    local p = lst and lst[1] and lst[1].pill
    local hp = p and p.health or 0
    local own = p and p.owner or "gone"
    outcome = (own == "friendly" and hp > (job.hp_at_dispatch or 0)) and "ok" or "no_change"
    detail = string.format("pill %s hp %d -> %d", own, job.hp_at_dispatch or -1, hp)
  end
  -- The man dying does NOT make the errand a failure, and conflating the two
  -- would corrupt the one number this whole design is meant to be judged on.
  -- "LGM deaths on side-quests should be ~0" is a safety metric; "the pill came
  -- back up" is an effectiveness metric. Observed on DH-Oil Rig at t=15183: a
  -- front-line rebuild took the corpse from 0 to 15 armour and the man was
  -- killed on the walk home. That is a WIN with a cost, not an abort, and
  -- filing it as an abort would have made the pool look worse and safer than
  -- it is at the same time. So the world's verdict decides ok/not-ok, and the
  -- man's fate rides along as a chip on whichever line is printed.
  if timeout and not home then outcome = "timeout" end
  local lgm_chip = dead and ", LGM KILLED on this trip" or ""

  if outcome == "ok" then
    print2(string.format(
      "BP_DONE t=%d job=%s target=(%d,%d) outcome=ok took=%dt lgm=%s (%s%s)",
      now, job.type, job.mx, job.my, age, dead and "dead" or "home",
      detail, lgm_chip))
  else
    print2(string.format(
      "BP_ABORT t=%d job=%s target=(%d,%d) why=%s took=%dt lgm=%s (%s%s)",
      now, job.type, job.mx, job.my,
      dead and (outcome .. "+lgm_dead") or outcome,
      age, dead and "dead" or "home", detail, lgm_chip))
  end
  -- QUICK_REPAIR_DONE / QUICK_REPAIR_ABORT: how a quick repair ended.
  if job.quick then
    print2(string.format(
      "%s t=%d pill=(%d,%d) outcome=%s took=%dt lgm=%s",
      outcome == "ok" and "QUICK_REPAIR_DONE" or "QUICK_REPAIR_ABORT",
      now, job.mx, job.my, outcome, age, dead and "dead" or "home"))
  end
  -- REPAIR_CLAIM_CLEAR: the repair claim leaves with the job (bpj goes back
  -- to "-" on the next /info extra send).
  if BRAIN_DEBUG_MODE then
    if C.BUILDER_REPAIR_CLAIM_SHARE and job.type ~= "farm" then
      print2(string.format(
        "REPAIR_CLAIM_CLEAR t=%d pill=(%d,%d) arrive=%s player=%s why=%s",
        now, job.mx, job.my, tostring(job.arrive_tick or "-"),
        tostring(info.player_number), dead and (outcome .. "+builder_dead") or outcome))
    end
  end
  state._bp_last = { type = job.type, mx = job.mx, my = job.my,
                     outcome = outcome, lgm_dead = dead or nil, tick = now }
  -- C.SEND_STEER_DROP_ON_JOB_END: the job's send-steer lock ends with it.
  danger.drop_job_steer(state, job, now, "job_end")
  state._bp_job = nil
end

-- -------------------------------------------------------------------------
-- seed_job — the FEEDER entry point (plan section 7).
--
-- repair_pill splits by whether the TANK must move:
--   in-leash  -> the pool's job (a side-quest row, discovered above);
--   out-of-leash -> stays a TANK goal meaning "relocate so the repair becomes
--                leash-reachable". On arrival it does NOT dispatch itself; it
--                seeds the pool with a top-priority job and the pool executes.
-- The defend->repair handoff (defend_pill + goal.repair) is the same shape and
-- feeds the same way. ONE EXECUTOR, several feeders -- which is the whole
-- point: before this, a repair could be dispatched from builder.decide's
-- Priority 0.4 with no claim, no job record and no panel row, in parallel with
-- a pool that did not know it had happened.
--
-- A seeded job bypasses the MODE gate (the tank's whole goal IS this repair),
-- the leash (the goal's own danger-blended dispatch range decides how close is
-- close enough) and the tree reserve, but nothing else: under-fire, `have >=
-- need` wood, path safety, the ally claim, MIN_SCORE and the shell gate all
-- still apply, and are all evaluated by the same score_row.
--
-- It does NOT buy a place at the front of the queue (2026-09-06,
-- BUILDER_POOL_SEEDED_COMPETES): the row is scored and ordered like every
-- other, and the goal's stake in its own pill is priced by
-- BUILDER_POOL_GOAL_PILL_BONUS. Nor does the feeder goal shut the other rows
-- out with a `mode_owned` of its own -- see M.eligibility.
-- -------------------------------------------------------------------------
function M.seed_job(state, mx, my, src)
  state._bp_seed = { mx = mx, my = my, src = src, tick = state.tick or 0 }
end

-- -------------------------------------------------------------------------
-- repair_feeder — the goal-driven half of the split, run at the top of
-- update() so a seeded job is scored on the SAME tick the goal asks for it.
--
-- This is builder.decide()'s old Priority 0.4 gate, moved wholesale. It used
-- to `return {action = BUILDMODE_PBOX}` directly, which meant a repair could
-- go out with no job record, no ally claim and no panel row, in parallel with
-- a pool that had no idea it had happened. Now it SEEDS and the pool executes.
-- The gate itself is unchanged, including every print2 the tests read:
--
--   * danger-blended distance cap: insist on REPAIR_DISPATCH_DIST_BASE when
--     calm, widening toward DIST_DANGEROUS as threat_at_tank climbs from
--     DANGER_LOW to DANGER_HIGH. The tank keeps closing either way; we just
--     stop EARLIER when staying close would cost armour.
--   * enemy-near hold (REPAIR_HOLD_ENEMY_NEAR_ENABLED, default OFF).
--   * under-fire hold (REPAIR_HOLD_UNDER_FIRE_ENABLED, default ON): a shell
--     landed on the PILL less than REPAIR_QUIET_TICKS ago. Distinct from the
--     pool's own under-fire clock, which is about the TANK.
--
-- Two feeders, one executor: goal.kind == "repair_pill" (the out-of-leash
-- relocate arriving), and defend_pill + goal.repair (the ARRIVED handoff),
-- whose target comes from goal.pill_mx/my because a defend goal's own mx/my
-- can be a hold tile beside the pill.
-- -------------------------------------------------------------------------
function M.repair_feeder(state, world, info, now)
  local g = state.goal
  if not g then return end
  local px, py, src
  if g.kind == "repair_pill" then
    px, py, src = g.mx, g.my, "repair_pill"
  elseif g.kind == "defend_pill" and g.repair then
    px = g.pill_mx or g.mx
    py = g.pill_my or g.my
    src = "defend_repair"
    -- C.DEFEND_DEAD_SUPPORT: a support pill heated during this dead-pill
    -- defend is repaired first (dead_support.lua state._ds_repair).
    local rp = C.DEFEND_DEAD_SUPPORT and g.dead_pill and state._ds_repair
    if rp then px, py, src = rp.mx, rp.my, "dead_support_repair" end
  end
  if not (px and py) then return end
  if info.man_status ~= C.LGM_INTANK or info.inboat then return end

  local tmx = bit.rshift(info.tankx, 8)
  local tmy = bit.rshift(info.tanky, 8)
  local dist = M.leash_dist(tmx, tmy, px, py)
  local DANGER_LOW     = C.REPAIR_DISPATCH_DANGER_LOW or 50
  local DANGER_HIGH    = C.REPAIR_DISPATCH_DANGER_HIGH or 150
  local DIST_BASE      = C.REPAIR_DISPATCH_DIST_BASE or 5
  local DIST_DANGEROUS = C.REPAIR_DISPATCH_DIST_DANGEROUS or 12
  local danger_at_tank = (state.perc and state.perc.threat_at_tank) or 0
  local t = (danger_at_tank - DANGER_LOW) / (DANGER_HIGH - DANGER_LOW)
  if t < 0 then t = 0 elseif t > 1 then t = 1 end
  local blend_max = DIST_BASE + (DIST_DANGEROUS - DIST_BASE) * t
  -- ...but never TIGHTER than the leash. The split (goals.lua) takes the
  -- pool-5 row to INF as soon as the pill is inside BUILDER_POOL_LEASH, on the
  -- grounds that the man can walk it from here. If the feeder still insisted
  -- on the calm 5, everything between 5 and 8 was a dead zone: the tank goal
  -- had stood down, the feeder had not yet stood up, and the mode was still
  -- "gather" (repair_pill's mode) so the ordinary side-quest path denied
  -- mode_owned as well. The goal then lost the next replan and the pill was
  -- simply abandoned -- observed at t=293..353 of the variant-B arena, where
  -- the bot went on to shoot its own pill down for a reposition instead.
  -- One number decides "close enough for the man": the leash. The danger
  -- widening still applies on top, so a tank being shelled can still dispatch
  -- from further out than 8.
  --
  -- 2026-09-05: that number is now the REPAIR leash (11 under the linear
  -- formula), not the farm leash, and it has to be -- this is a repair feeder.
  -- Leaving it at 8 would rebuild exactly the dead zone the paragraph above
  -- describes, three tiles further out: builder_can_repair (also on the repair
  -- leash) takes the tank's pool-5 row to INF at 11, so between 9 and 11 the
  -- tank goal would have stood down while the feeder had not yet stood up, and
  -- the ordinary side-quest path would still be denying mode_owned.
  local effective_max = math.max(blend_max, M.repair_leash())
  local in_range = dist <= effective_max
  -- 2026-11-03 REPAIR_STANDOFF: a repair_pill goal with a standoff square
  -- (repair_standoff.lua) sends the builder from that square and from no
  -- other: the dispatch cap is REPAIR_DISPATCH_DIST_DANGEROUS, and the tank
  -- has to be on the square. No standoff (mode push or clear): as before.
  local _so = (src == "repair_pill") and RS.active(state, g) or nil
  if _so then
    effective_max = DIST_DANGEROUS
    in_range = (tmx == _so.mx and tmy == _so.my) and dist <= effective_max
  end
  local has_trees = (info.trees or 0) > 0
  -- C.DEFEND_DEAD_PILL: a dead-pill defend seeds a REBUILD, which needs the
  -- rebuild row's wood, not one tree.
  if src == "defend_repair" and g.dead_pill and C.DEFEND_DEAD_PILL then
    has_trees = (info.trees or 0) >= (C.BUILDER_POOL_TREES_REBUILD or 4)
  end

  local _tgt_pill
  do
    local lst = world.pill_at and world.pill_at[py * 256 + px]
    _tgt_pill = lst and lst[1] and lst[1].pill
  end
  local enemy_hold = false
  if C.REPAIR_HOLD_ENEMY_NEAR_ENABLED then
    local tp = _tgt_pill
    if tp and tp._enemy_near_tick
       and ((state.tick or 0) - tp._enemy_near_tick) < (C.REPAIR_HOLD_ENEMY_NEAR_TICKS or 400) then
      enemy_hold = true
    end
  end
  local under_fire_hold, _uf_age = false, nil
  -- BUILDER_SEND_CERTAIN_DEATH_ONLY: shells landing on the pill are not a
  -- refusal; the pool's winner asks danger.lgm_certain_death.
  if C.REPAIR_HOLD_UNDER_FIRE_ENABLED and not C.BUILDER_SEND_CERTAIN_DEATH_ONLY then
    local lh = _tgt_pill and _tgt_pill.last_hit_tick
    if lh and lh > 0 then
      _uf_age = (state.tick or 0) - lh
      if _uf_age < (C.REPAIR_QUIET_TICKS or 75) then under_fire_hold = true end
    end
  end
  if under_fire_hold and (state._bhuf_log_tick or -1) ~= (state.tick or 0) then
    state._bhuf_log_tick = state.tick or 0
    print2(string.format(
      "BUILDER_HOLD_UNDER_FIRE t=%d pill=(%d,%d) hit_age=%d quiet=%d goal=%s"
      .. " -- LGM stays aboard while shells are still landing",
      state.tick or 0, px, py, _uf_age or -1, C.REPAIR_QUIET_TICKS or 75,
      g.kind or "?"))
  end
  local _hold = enemy_hold or under_fire_hold
  local ticks = (in_range and has_trees and not _hold)
    and M.lgm_trip(state, info, px, py) or nil
  local can_dispatch = in_range and has_trees and not _hold and ticks ~= nil

  if BRAIN_DEBUG_MODE then
    local r, gg, bb
    if can_dispatch then       r, gg, bb =   0, 255,   0
    elseif not in_range then   r, gg, bb = 255, 220,   0
    else                       r, gg, bb = 255, 100, 100 end
    viz.circle("repair_pill_viz", px + 0.5, py + 0.5, 0.55, r, gg, bb, 220)
    viz.circle("repair_pill_viz", px + 0.5, py + 0.5, 0.30, r, gg, bb, 180)
    local tank_fx, tank_fy = info.tankx / 256.0, info.tanky / 256.0
    viz.line("repair_pill_viz", tank_fx, tank_fy, px + 0.5, py + 0.5, r, gg, bb, 120)
    viz.text("repair_pill_viz", tank_fx + 0.6, tank_fy - 1.2,
             string.format("Repair d=%s/%.1f tr=%d dgr=%d lgm=%d%s",
                           M.fmt_ld(dist), effective_max, info.trees or 0,
                           math.floor(danger_at_tank or 0),
                           math.floor(ticks or 0),
                           under_fire_hold
                             and string.format(" HOLD(under fire %dt)", _uf_age or -1)
                             or (enemy_hold and " HOLD(enemy near)" or "")),
             "topleft", r, gg, bb, 240)
    print2(string.format(
      "REPAIR_DISPATCH_CHECK t=%d pill=(%d,%d) tank=(%d,%d) dist=%s eff_max=%.1f trees=%d danger=%d lgm_ticks=%d"
      .. " hold=%s (enemy_near=%s under_fire=%s hit_age=%s) goal=%s can=%s",
      state.tick or 0, px, py, tmx, tmy, M.fmt_ld(dist), effective_max, info.trees or 0,
      math.floor(danger_at_tank or 0), math.floor(ticks or 0), tostring(_hold),
      tostring(enemy_hold), tostring(under_fire_hold),
      _uf_age and tostring(_uf_age) or "-", g.kind or "?", tostring(can_dispatch))
      .. (_so and string.format(" standoff=(%d,%d)", _so.mx, _so.my) or ""))
  end

  if can_dispatch then
    M.seed_job(state, px, py, src)
    state._bp_seed.eta = ticks
    state._bp_seed.uf_age = _uf_age
  end
end

-- -------------------------------------------------------------------------
-- ping_force — THE PING DEFEND REPAIR (C.PING_DEFEND_REPAIR, 2026-09-26).
--
-- Is this bot holding a human's bot-command PING defend order on one of our
-- pills that needs armour, with the tank close enough to send the man?  (The
-- repair feeder's seed is not enough: the order-injected defend goal never
-- carries goal.repair, the pool's own defend_pill row carries it only when
-- its repair handoff fires, and a seeded dispatch clears the defend goal.)
-- Then that pill's row is FORCED (see the constants.lua note for the full
-- list of what it waives and keeps).  Read off state._order -- the held order --
-- and NOT off state.goal: the ordered defend goal is an alarm goal, which
-- init.lua's validity hook drops inside 9 tiles and the order re-injects, so
-- the goal kind flickers while the order does not.
--
-- Returns force, why, dist:
--   force  nil, or { tid, mx, my, hp, missing, sender, dist, range, step }
--          where step is "repair" (we carry >= 1 tree) or "harvest" (none);
--   why    the reason it is off (nil when on), for PING_REPAIR_FORCE_END and
--          the panel header;
--   dist   straight-line tiles tank -> pill when a pill was found.
-- -------------------------------------------------------------------------
function M.ping_force(state, world, info, now)
  if not C.PING_DEFEND_REPAIR then return nil, "knob_off" end
  local o = state._order
  if not (C.BOT_COMMANDS_ENABLED and o and o.kind == "defend_pill"
          and o.ping and o.tid) then
    return nil, "no_ping_defend_order"
  end
  local p = world.pills and world.pills[o.tid]
  if not p then return nil, "pill_gone" end
  if p.owner ~= "friendly" or p.in_tank or p.carrier then
    return nil, "not_ours"
  end
  local hp = p.health or 0
  if hp <= 0 then return nil, "pill_dead" end
  local maxhp = C.PILLS_MAX_HEALTH or 15
  if hp >= maxhp then return nil, "full_health" end
  local tmx = bit.rshift(info.tankx, 8)
  local tmy = bit.rshift(info.tanky, 8)
  local dx, dy = tmx - p.mx, tmy - p.my
  local dist = math.sqrt(dx * dx + dy * dy)
  -- The order is PAUSED at critical armour (goals.lua override 3c); the tank
  -- is about to run, and a man sent out now walks home to an empty tile.
  if (info.armour or 0) <= (C.ARMOUR_CRITICAL or 0) then
    return nil, "order_paused_armour", dist
  end
  -- The tank's live goal is a flee / resupply run. Both kinds are REACTIVE
  -- (C.ORDER_REACTIVE_KINDS), so the order pass does not reject them, and a
  -- defend order needs shells, so ORDER_REFUEL_SKIP_NO_SHELLS does not reject
  -- refuel_at_base either: at low armour or shells it outbids the order and
  -- the tank drives to a base. A man sent out now would be left behind.
  -- (The dynamic flee threshold in goals.lua only applies in an attack_pill /
  -- pill_place fight, never under a defend order; flee_pill likewise only
  -- comes from those two goals.)
  local gk = state.goal and state.goal.kind
  if gk == "refuel_at_base" or gk == "flee_to_base" then
    return nil, "tank_fleeing", dist
  end
  local range = C.PING_DEFEND_REPAIR_RANGE or 10
  if dist > range then return nil, "out_of_range", dist end
  return {
    tid = o.tid, mx = p.mx, my = p.my, hp = hp, missing = maxhp - hp,
    sender = o.sender, dist = dist, range = range,
    -- The engine refuses a pill repair below lgm_cost_pill_repair (1) trees
    -- (lgm.c LGM_PILL_REQUEST) and spends only what the damage needs, so one
    -- tree is enough to go; none means the man harvests first.
    step = ((info.trees or 0) >= 1) and "repair" or "harvest",
  }, nil, dist
end

-- Mark a row FORCED. `step` is "repair" (the pill's own row; the default) or
-- "harvest" (the farm row picked while we carry no wood). The repair row drops
-- the discovery guards (take_blocker / friendly_fire / blocked / repos) and
-- the leash, and asks for exactly one tree.
function M.mark_forced(row, force, step)
  row.forced     = step or "repair"
  row.force_by   = force.sender
  row.force_tid  = force.tid
  row.force_dist = force.dist
  row.force_hp   = force.hp
  if row.forced == "repair" then
    row.hard, row.out_of_leash, row.seeded = nil, nil, nil
    row.trees_need = 1
  end
end

-- PING_REPAIR_FORCE (start, and each step change) / PING_REPAIR_FORCE_END
-- (with the reason). Edge-triggered on (pill, step), so a force that holds
-- for a minute is one line.
function M.log_force(state, info, now, force, why, dist)
  local prev = state._ping_force_key
  if force then
    local key = string.format("%d:%s", force.tid, force.step)
    if prev ~= key then
      state._ping_force_key = key
      print2(string.format(
        "PING_REPAIR_FORCE t=%d pill=%d@(%d,%d) from p%s hp=%d/%d dist=%.1f<=%d"
        .. " step=%s trees=%d%s",
        now, force.tid, force.mx, force.my, tostring(force.sender), force.hp,
        C.PILLS_MAX_HEALTH or 15, force.dist, force.range, force.step,
        info.trees or 0, prev and (" was=" .. prev) or ""))
    end
  elseif prev then
    state._ping_force_key = nil
    print2(string.format(
      "PING_REPAIR_FORCE_END t=%d pill=%s why=%s dist=%s",
      now, string.match(prev, "^[^:]+") or "?", tostring(why),
      dist and string.format("%.1f", dist) or "-"))
  end
end

-- -------------------------------------------------------------------------
-- builder_can_repair — the repair_pill split, asked from the TANK pool.
--
-- "Is this pill something the man can already walk to from where the tank
-- stands?" If yes, the tank goal has nothing to add: the pool will do it
-- without moving the tank at all, and the goal row should say so rather than
-- spending a replan driving somewhere it is already close enough to.
-- Returns eta(ticks) when the pool can take it, else nil.
-- -------------------------------------------------------------------------
function M.builder_can_repair(state, world, info, p)
  if not C.BUILDER_POOL_ENABLED then return nil end
  if not p or p.owner ~= "friendly" then return nil end
  if info.man_status ~= C.LGM_INTANK or info.inboat then return nil end
  local tmx = bit.rshift(info.tankx, 8)
  local tmy = bit.rshift(info.tanky, 8)
  local leash = M.repair_leash()
  -- Spike care: the same reach as the pool's spike rows (discover).
  local spk = spike.care_at(state, p.mx, p.my, state.tick or 0)
  if spk then
    leash = math.max(leash, C.SPIKE_REPAIR_LEASH)
  end
  if M.leash_dist(tmx, tmy, p.mx, p.my) > leash then return nil end
  local maxhp = C.PILLS_MAX_HEALTH or 15
  local hp = p.health or 0
  -- REPAIR_SMALL_TOPUP: the pool's own topup minimum (discover). A live pill
  -- missing less than it gets no pool row, so handing it to the builder would
  -- leave it with nobody; it stays a repair_pill tank goal row instead.
  -- REPAIR_SPLIT_TOPUP_MIN_ALWAYS (Dec 10 2026): the same check for every
  -- bot, not only one with a human ally under REPAIR_SMALL_TOPUP. Without it,
  -- a bots-only team handed a pill missing 1-3 hp to a pool that has no row
  -- for it (BUILDER_POOL_TOPUP_MIN_MISSING = 4), so nobody repaired it. Case:
  -- debug session 20261209_235434_1_helm100c_g016 bot1, pill #3 at 12/15 from
  -- brain tick 10280 to 17643 (3.4-5.9 min), never repaired.
  if hp > 0 and ((C.REPAIR_SMALL_TOPUP and U.human_ally_boost(info))
                 or C.REPAIR_SPLIT_TOPUP_MIN_ALWAYS) then
    local tmin = spk and C.SPIKE_REPAIR_MIN_MISSING or M.topup_min_missing(info)
    local missing = maxhp - hp
    if missing < tmin then
      -- Edge-triggered on the pill: one line when the keep starts.
      local key = p.my * 256 + p.mx
      state._rsplit_keep = state._rsplit_keep or {}
      if state._rsplit_keep[key] ~= missing then
        state._rsplit_keep[key] = missing
        print2(string.format(
          "REPAIR_SPLIT t=%d pill@(%d,%d) hp=%d KEEP small_topup missing=%d min=%d"
          .. " -- the pool has no row this small, so the tank goal keeps it",
          state.tick or 0, p.mx, p.my, hp, missing, tmin))
      end
      return nil
    end
  end
  local need = (hp <= 0) and (C.BUILDER_POOL_TREES_REBUILD or 4)
               or math.ceil((maxhp - hp) / (C.PILL_REPAIR_AMOUNT or 4))
  if (info.trees or 0) < need then return nil end
  local out = M.lgm_trip(state, info, p.mx, p.my)
  if not out then return nil end
  return out
end

-- C.REPAIR_SPLIT_FALLBACK: the pool refusals a closer tank can fix. Each one
-- turns on the walk out and back to the tank: the leash, the score (trip
-- ticks), the enemy race along the walk, the reserve ETA, or no route. A
-- repair_pill goal drives the tank in, so the walk gets short.
M.SPLIT_FALLBACK_WHY = {
  out_of_leash = true, below_min_score = true, trip_race = true,
  trip_limit = true, reserve = true, unreachable = true,
}

-- split_fallback -- the repair_pill split's question (goals.lua pool 5):
-- "did the pool refuse this pill's repair row lately, for a reason a closer
-- tank fixes?" Returns the refusal record { t, why, reason }, or nil. nil
-- with the knob off, for a hard refusal, or for one older than
-- REPAIR_SPLIT_FALLBACK_TICKS.
function M.split_fallback(state, p, now)
  if not C.REPAIR_SPLIT_FALLBACK or not p then return nil end
  local rd = state._bp_rdeny
  local r = rd and rd[p.my * 256 + p.mx]
  if not r then return nil end
  if (now or 0) - r.t > (C.REPAIR_SPLIT_FALLBACK_TICKS or 150) then return nil end
  if not M.SPLIT_FALLBACK_WHY[r.why] then return nil end
  return r
end

-- C.BUILDER_HOLD_UNDER_PILL_FIRE: the winner gate's pill-shot test for one
-- row (danger.pill_shot_predict on the row's target and job). A quick
-- repair row (C.QUICK_REPAIR_ON_TAKE) is checked too (Andrew 2026-12-11).
-- A refused row gets row.reject "pill_shot(...)"; true. Knob off: false,
-- no work.
function M.pill_fire_reject(state, world, info, now, row)
  if not C.BUILDER_HOLD_UNDER_PILL_FIRE then return false end
  local res = danger.pill_send_check(state, world, info, now, "pool:" .. tostring(row.type),
                                     row.type, row.mx, row.my)
  if not (res and res.hit) then return false end
  local h = res.hit
  row.reject = string.format("pill_shot(pill #%s fired %s ends +%dt %s)", tostring(h.pill),
                             h.f and ("+" .. h.f .. "t") or "air", h.t or -1, tostring(h.how))
  row.reject_key = "pill_shot:" .. tostring(h.pill)
  return true
end

-- -------------------------------------------------------------------------
-- update — call once per tick from init.lua, AFTER builder.set_mode and
-- BEFORE builder.decide. Publishes state._builder_pool (the panel + the rung
-- both read it) and, when a winner survives the whole stack, the dispatch the
-- rung will issue.
--
-- The pool is computed even when it cannot possibly fire, because the PANEL
-- has to show why. That is the always-show rule the other strips follow.
-- -------------------------------------------------------------------------
function M.update(state, world, info, now)
  if BRAIN_PROFILE then OPT.zone_start("bp") end
  if C.BUILDER_FORWARD_BIAS then M.fwd_note(state, info, now) end
  danger.update_fire_clock(state, info, now)
  if BRAIN_PROFILE then OPT.zone("bp", "fire_clock") end
  M.update_job(state, world, info, now)
  if BRAIN_PROFILE then OPT.zone("bp", "update_job") end
  if not C.BUILDER_POOL_ENABLED then
    state._builder_pool = nil
    if BRAIN_PROFILE then OPT.zone_emit("bp") end
    return
  end

  -- Did LAST tick's winner actually go? The rung sits at Priority 1c, so
  -- decide() can return before ever reaching it -- the drowning road, the
  -- slow-terrain road, and the sea-plan tree reserve all bail above it. That
  -- is correct precedence (survival and spoken-for wood outrank an errand),
  -- but without this the pool would show a winner on the panel and then
  -- silently not dispatch it, which is exactly the class of unexplained
  -- "return nil" that builder.decide's own bail() machinery exists to stop.
  -- Edge-triggered on the row so a long drowning spell is one line.
  local prev = state._builder_pool
  if prev and prev.dispatch and not state._bp_job then
    local pd = prev.dispatch
    local pkey = string.format("%s:%d:%d", pd.type, pd.mx, pd.my)
    if state._bp_preempt_key ~= pkey then
      state._bp_preempt_key = pkey
      print2(string.format(
        "BP_DENY t=%d job=%s target=(%d,%d) reason=preempted_above_rung elig=%s"
        .. " score=%.0f trip=%s trees=%d/%d res=%d"
        .. " -- decide() bailed before Priority 1c (drowning road / slow-terrain"
        .. " road / sea-plan tree reserve all outrank an errand)",
        now, pd.type, pd.mx, pd.my,
        prev.reason and tostring(prev.reason) or "yes",
        pd.score or 0, tostring(pd.trip or "-"),
        info.trees or 0, pd.trees_need or 0, prev.reserve or 0))
    end
  else
    state._bp_preempt_key = nil
  end

  state._bp_seed = nil
  M.log_claims_rx(state, info, now)   -- REPAIR_CLAIM_RX (debug log only)
  if BRAIN_PROFILE then OPT.zone("bp", "pre") end
  M.repair_feeder(state, world, info, now)
  if BRAIN_PROFILE then OPT.zone("bp", "repair_feeder") end
  -- C.QUICK_REPAIR_ON_TAKE: the take blocker's repair window (quick_repair.lua).
  -- Only a "send" makes a quick row; every other answer leaves the pool as it
  -- was, with the blocker refused (take_blocker) like before.
  local quick = QR.evaluate(state, world, info, now)
  if BRAIN_PROFILE then OPT.zone("bp", "quick_repair") end
  if quick and quick.result ~= "send" then quick = nil end
  local quick_pill = quick and world.pills and world.pills[quick.id] or nil
  if quick and not quick_pill then quick = nil end

  local b = state.builder
  local goal = state.goal or {}
  local reserve, r_base, r_pills, r_goal, r_sea = M.tree_reserve(state, info, b)
  local ok, reason, d = M.eligibility(state, world, info, now)
  -- THE PING DEFEND REPAIR (PING_DEFEND_REPAIR): nil with the knob off, so
  -- everything below that reads `force` is skipped and the pool is unchanged.
  local force, force_why, force_dist = M.ping_force(state, world, info, now)
  M.log_force(state, info, now, force, force_why, force_dist)
  if BRAIN_PROFILE then OPT.zone("bp", "reserve_elig_force") end

  local bp = {
    tick = now,
    owner_kind = goal.kind or "none",
    owner_mode = (b and b.mode) or "none",
    owner_sub  = goal.substate,
    ok = ok, reason = reason, detail = d,
    reserve = reserve, r_base = r_base, r_pills = r_pills,
    r_goal = r_goal, r_sea = r_sea,
    reserve_eta = b and b.reserve_eta or nil,
    reserve_why = b and b.reserve_why or nil,
    trees = info.trees or 0,
    man_status = info.man_status,
    inboat = info.inboat,
    job = state._bp_job,
    rows = {}, dispatch = nil,
    force = force, force_why = force_why, force_dist = force_dist,
  }
  state._builder_pool = bp

  -- Hard preconditions that are not "eligibility" but physics: no man, no
  -- errand. Kept out of the reason ladder so the panel's elig line stays about
  -- decisions rather than about whether the man is standing in the tank.
  local can_send = info.man_status == C.LGM_INTANK and not info.inboat
                   and not state._bp_job
  bp.can_send = can_send

  -- THE FEEDER'S OWN RESERVATION, and the third place it used to speak for the
  -- whole pool. builder.lua sets b.reserve_eta = 0 / "repair_feeder" whenever
  -- the goal is repair_pill or defend_pill+repair -- "my seeded job is pending,
  -- nobody else may take the man". A zero-tick reservation rejects EVERY other
  -- row (`reserve(0 < trip N)`) before it can outscore anything, which is the
  -- mode gate's mistake in another form: under BUILDER_POOL_SEEDED_COMPETES the
  -- seeded job is not "pending", it is a ROW, and it wins or loses on its
  -- score like the rest. Measured on the first run of tests/seeded_repair_test
  -- arena A: with the mode gate open the 5-hp repair still read
  -- `BP_DENY ... reason=reserve(0 < trip 346) ... score=74` while the seeded
  -- 1-hp top-up took the man at 20.
  --
  -- Narrow on purpose: ONLY the feeder's own 0, never the wall-shield / sea /
  -- placement reservations, which are about work the man is genuinely needed
  -- for later. The seeded row already waived it for itself (seed_ctx passes
  -- nil); this waives it for the rows it is competing against, and the verdict
  -- line says so.
  local ctx_reserve_eta = bp.reserve_eta
  if C.BUILDER_POOL_SEEDED_COMPETES and ctx_reserve_eta == 0
     and bp.reserve_why == "repair_feeder" then
    ctx_reserve_eta = nil
    bp.reserve_waived = "seeded_competes"
  end

  local ctx = { ok = ok, reason = reason, reserve = reserve, r_base = r_base,
                reserve_eta = ctx_reserve_eta }

  -- A seeded job (repair_pill arrival / defend->repair handoff) is a row like
  -- any other, but it enters with three gates already answered by the goal
  -- that seeded it:
  --   * the MODE gate -- the tank's whole goal IS this repair;
  --   * the LEASH -- the goal's own danger-blended dispatch range (5 calm,
  --     widening to 12 under fire) is what decided "close enough", and
  --     narrowing that to the leash would change committed-repair behaviour;
  --   * the TREE RESERVE, all of it. The reserve exists to stop an
  --     OPPORTUNISTIC side-quest eating wood the tank's own plans need. A
  --     seeded job IS the tank's own plan -- the whole goal is this repair --
  --     so holding wood back from it reserves the job's wood against the job.
  --     (The goal component always was waived for that reason; 20260903_105448
  --     showed the other two doing the same thing from one step further out:
  --     base 4 + pills 16 + sea 21 = 41 against 21 trees refused a committed
  --     ONE-tree repair, every tick, for 20 minutes.) A seeded row therefore
  --     asks for exactly its own tree cost, `have >= need`, and nothing more.
  -- Nothing else is waived. In particular the UNDER-FIRE clock still applies
  -- (seed_ctx takes d.fire_ok, not `true`): "my goal is this repair" is a
  -- reason to own the man, not a reason to walk him out of a tank that is
  -- being shelled. Every reject in score_row still runs -- MIN_SCORE, the
  -- `have >= need` wood test, ally_repairing, ally_capturing, the reserve ETA,
  -- unreachable, path safety on a non-linear row and the shell gate.
  --
  -- WHAT SEEDING NO LONGER BUYS (BUILDER_POOL_SEEDED_COMPETES, 2026-09-06).
  -- It used to buy three more things that were never part of the bargain: the
  -- front of the sort whatever the row scored; -- because the feeder goal was
  -- excluded from BUILDER_POOL_TRAVEL_GOALS -- a pool-wide `mode_owned` that
  -- shut every OTHER row out behind it; and the feeder's own
  -- `reserve_eta = 0` (see the block above the ctx table), which rejected every
  -- competitor with `reserve(0 < trip N)` for good measure. All three are gone
  -- when the knob is on, and all three come back with it. The seeded row is
  -- scored by the same formula, must clear the same MIN_SCORE, and is ordered
  -- by score; the mode gate its neighbours see is the one they would have seen
  -- had the goal never seeded (M.eligibility). The three waivers above are the
  -- whole of what "seeded" now means, and the goal's interest in its own pill
  -- is priced instead by BUILDER_POOL_GOAL_PILL_BONUS -- a factor IN the score
  -- and printed beside it. With the knob off, the old first-place ordering and
  -- the old exclusion both come back.
  local seed = state._bp_seed
  local seed_ctx = { ok = d.fire_ok, reason = d.fire_reason,
                     reserve = 0,
                     reserve_eta = nil }

  -- The QUICK row's context (C.QUICK_REPAIR_ON_TAKE). quick_repair.evaluate
  -- already answered the man, the wood, the window and certain death, so the
  -- row waives the mode check (the take owns the builder), the fire clock, the
  -- tree reserve, the goal's reserve_eta and MIN_SCORE. It keeps the spike
  -- pair wait and every per-row reject in gate_row: `have >= need` wood,
  -- unreachable, the ally claim and ally capture.
  local quick_ctx = quick and { ok = not d.spike_wait, reason = "spike_pair_second",
                                reserve = 0, reserve_eta = nil,
                                waive_min = true, not_idle = true } or nil

  -- The FORCED row's context (PING_DEFEND_REPAIR). Like the seed's, it keeps
  -- the man-safety half of the eligibility stack -- the tank's under-fire
  -- clock AND a fire_exchange substate (shells flying either way) -- and drops
  -- the rest: the mode_owned gate, the tree reserve (the row asks for its own
  -- one tree), the goal's reserve_eta and MIN_SCORE. The farm rows get it too
  -- while the force's step is "harvest", so the harvest can be forced.
  local force_ctx = nil
  if force then
    local fok, freason = d.fire_ok, d.fire_reason
    if d.mode_reason and string.find(d.mode_reason, "^fire_exchange") then
      fok, freason = false, d.mode_reason
    end
    force_ctx = { ok = fok, reason = freason, reserve = 0,
                  reserve_eta = nil, waive_min = true, not_idle = true }
  end

  if BRAIN_PROFILE then OPT.zone("bp", "ctx") end
  local rows = M.discover(state, world, info)
  if BRAIN_PROFILE then OPT.zone("bp", "discover") end
  local seed_seen = false
  local force_seen = false
  local quick_seen = false
  for _, row in ipairs(rows) do
    local rctx = ctx
    if force and row.type ~= "farm" and row.id == force.tid then
      -- The forced pill. It replaces a seed on the same tile (the seed would
      -- clear the defend goal on dispatch; the order must keep running).
      M.mark_forced(row, force)
      force_seen = true
      if seed and row.mx == seed.mx and row.my == seed.my then seed_seen = true end
      rctx = force_ctx
    elseif quick and row.type ~= "farm" and row.mx == quick.mx
           and row.my == quick.my then
      -- The take blocker inside its repair window: the take_blocker refusal
      -- and the leash are waived for this row on this tick. pill_blocked's
      -- other reasons (blocked, repos, friendly_fire, our_target) still hold.
      row.quick = true
      row.hard = pill_blocked(state, quick_pill, true, info, quick.walk, world)
      row.out_of_leash = nil
      quick_seen = true
      rctx = quick_ctx
    elseif seed and row.mx == seed.mx and row.my == seed.my then
      row.seeded = seed.src
      row.out_of_leash = nil
      row.hard = nil
      seed_seen = true
      rctx = seed_ctx
    end
    M.score_row(state, world, info, now, row, rctx)
    if row.forced then M.apply_force_bonus(row) end
  end
  -- C.BUILDER_FORWARD_BIAS: in a forest block, the square further along the
  -- travel direction (M.farm_block_fwd). Farm rows are scored with ctx. Only
  -- while the man can be sent (no extra walks while he is out).
  if C.BUILDER_FORWARD_BIAS and can_send then
    for i, row in ipairs(rows) do
      if row.type == "farm" then
        local alt = M.farm_block_fwd(state, world, info, now, row, ctx)
        if alt then rows[i] = alt end
      end
    end
  end
  -- The forced pill was not offered by discovery: it is missing less than
  -- BUILDER_POOL_TOPUP_MIN_MISSING. (Discovery reaches 2 x the repair leash,
  -- 22 tiles Manhattan, and 10 tiles straight line is at most 14 Manhattan,
  -- so "beyond discovery" can only happen if PING_DEFEND_REPAIR_RANGE is
  -- raised above 15.) Synthesise its row, the way a seed's is synthesised.
  if force and not force_seen then
    local row = {
      type = "topup", id = force.tid, mx = force.mx, my = force.my,
      dist = U.rdist(bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8),
                     force.mx, force.my),
      hp = force.hp, missing = force.missing, own = "friendly",
    }
    M.mark_forced(row, force)
    M.score_row(state, world, info, now, row, force_ctx)
    M.apply_force_bonus(row)
    rows[#rows + 1] = row
    if seed and seed.mx == force.mx and seed.my == force.my then seed_seen = true end
  end
  if quick and not quick_seen then
    -- Discovery does not offer a blocker missing less than
    -- BUILDER_POOL_TOPUP_MIN_MISSING; the quick repair wants any damage.
    local maxhp = C.PILLS_MAX_HEALTH or 15
    local row = {
      type = (quick.hp <= 0) and "rebuild" or "topup",
      id = quick.id or -1, mx = quick.mx, my = quick.my,
      dist = U.rdist(bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8),
                     quick.mx, quick.my),
      hp = quick.hp, missing = maxhp - quick.hp, own = "friendly",
      trees_need = quick.trees_need, quick = true,
      hard = pill_blocked(state, quick_pill, true, info, quick.walk, world),
    }
    M.score_row(state, world, info, now, row, quick_ctx)
    rows[#rows + 1] = row
  end
  if seed and not seed_seen then
    -- The feeder named a tile ordinary discovery does not offer. The common
    -- case is a LIGHTLY damaged pill: discovery ignores anything missing less
    -- than BUILDER_POOL_TOPUP_MIN_MISSING (one tree's worth), because walking
    -- the man out for two points of armour is not a side-quest worth having.
    -- But a committed repair_pill / defend->repair goal has already decided it
    -- IS worth it, and before this module that dispatch simply happened. So
    -- synthesise the row rather than dropping the seed: the tank goal is
    -- allowed to spend the man on work the pool would not have chosen itself.
    local lst = world.pill_at and world.pill_at[seed.my * 256 + seed.mx]
    local sp = lst and lst[1] and lst[1].pill
    if sp then
      local maxhp = C.PILLS_MAX_HEALTH or 15
      local hp = sp.health or 0
      local row = {
        type = (hp <= 0) and "rebuild" or "topup",
        id = lst[1].id or -1, mx = seed.mx, my = seed.my,
        dist = U.rdist(bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8),
                       seed.mx, seed.my),
        hp = hp, missing = maxhp - hp, own = sp.owner,
        trees_need = (hp <= 0) and (C.BUILDER_POOL_TREES_REBUILD or 4)
                     or math.max(1, math.ceil((maxhp - hp)
                                              / (C.PILL_REPAIR_AMOUNT or 4))),
        seeded = seed.src,
      }
      M.score_row(state, world, info, now, row, seed_ctx)
      rows[#rows + 1] = row
      seed_seen = true
    else
      -- No pill there at all any more (it died and was collected, or the tile
      -- moved). Edge-triggered so a stale feeder cannot log every tick.
      local skey = string.format("%d:%d:%s", seed.mx, seed.my, tostring(seed.src))
      if state._bp_seed_drop_key ~= skey then
        state._bp_seed_drop_key = skey
        print2(string.format(
          "BP_SEED_DROP t=%d target=(%d,%d) src=%s reason=no_pill_there"
          .. " -- the feeder's goal outlived its pill",
          now, seed.mx, seed.my, tostring(seed.src)))
      end
      state._bp_seed = nil
    end
  end
  if seed_seen then state._bp_seed_drop_key = nil end
  -- NO WOOD: step 1 of the force is a harvest. The farm rows were scored
  -- with the normal ctx above, so every row the panel shows keeps the verdict
  -- the pool gives it without the force. Here each farm row is gated AGAIN,
  -- on a copy, with force_ctx (MIN_SCORE, mode_owned and reserve_eta waived;
  -- the farm path-safety gate and the man-safety gates kept). Of the copies
  -- that pass, the one with the shortest walk out -- the nearest forest the
  -- man can actually reach -- ties by tile key, replaces its row and is
  -- forced. No trip is walked twice: gate_row reuses the row's trip.
  if force and force.step == "harvest" then
    local best, best_i = nil, nil
    for i, r in ipairs(rows) do
      if r.type == "farm" and r.out_ticks then
        local fr = {}
        for k, v in pairs(r) do fr[k] = v end
        M.gate_row(state, world, info, now, fr, force_ctx)
        if not fr.reject
           and (not best or fr.out_ticks < best.out_ticks
                or (fr.out_ticks == best.out_ticks
                    and (fr.my * 256 + fr.mx) < (best.my * 256 + best.mx))) then
          best, best_i = fr, i
        end
      end
    end
    if best then
      rows[best_i] = best
      M.mark_forced(best, force, "harvest")
      M.apply_force_bonus(best)
    end
    bp.force_harvest = best
  end
  if BRAIN_PROFILE then OPT.zone("bp", "score_rows") end
  order_rows(rows)
  bp.rows = rows
  if BRAIN_PROFILE then OPT.zone("bp", "order") end

  -- THE SHELL GATE. A HARD STOP at the moment of dispatch, not a score term,
  -- and deliberately the LAST thing asked: it is the only test here that flies
  -- a real object forward, so it is paid for exactly once -- on the row that
  -- has already passed every other gate and is about to send the man out.
  --
  -- Refusing does not retire the row. The shell is gone in a handful of ticks
  -- and the same row wins the next tick it is clear, which is the whole point:
  -- "not this tick", never "not this job". A refused row falls through to the
  -- next candidate, because a different target is a different walk and may be
  -- perfectly clear of the same round.
  local winner = nil
  -- C.BUILDER_HOLD_UNDER_PILL_FIRE: a row whose trip a predicted pill shot
  -- hits is rejected (M.pill_fire_reject), a quick repair of a take blocker
  -- (C.QUICK_REPAIR_ON_TAKE) too.
  if can_send then
    for _, row in ipairs(rows) do
      -- C.BUILDER_ENEMY_TANK_KEEPOUT (builder_keepout.lua): a visible enemy
      -- tank within the keep-out radius of the row's target or the walk
      -- rejects the row (reason enemy_keepout) and the next row is asked.
      if not row.reject
         and not (C.BUILDER_ENEMY_TANK_KEEPOUT
                  and require("builder_keepout").pool_deny(state, info, now, row))
         and not M.pill_fire_reject(state, world, info, now, row)
         -- C.BUILD_OFF_ALLY_FIRE_LINE: not on a human ally's fire lane.
         and not (C.BUILD_OFF_ALLY_FIRE_LINE and row.mx
                  and require("ally_fire_lane").on_lane(state, row.mx, row.my, "pool:" .. tostring(row.type))) then
        -- BUILDER_SEND_CERTAIN_DEATH_ONLY: the improved prediction, run
        -- whatever BUILDER_POOL_SHELL_GATE says. Off: lgm_shell_gate.
        -- A quick row always asks the certain-death prediction (its rule).
        local cd = C.BUILDER_SEND_CERTAIN_DEATH_ONLY or row.quick
        local hit
        if cd then
          hit = danger.lgm_certain_death(world, info, row.mx, row.my, row.type)
          if hit then
            danger.log_certain_death(now, "pool:" .. tostring(row.type),
                                     row.mx, row.my, hit)
          end
        else
          hit = danger.lgm_shell_gate(world, info, row.mx, row.my, row.type)
        end
        if hit then
          row.shell_hit = hit
          -- Every factor the refusal turned on is on the line: WHOSE shell,
          -- HOW MANY engine ticks from now it lands, and WHICH of the three
          -- endings it is (ends on our hull / runs out of life over open
          -- ground / detonates on the wall or pill the man is standing on).
          row.reject = string.format("shell_will_hit (shell from %s at +%dt, %s)",
                                     hit.src, hit.t, tostring(hit.how))
          -- Deny lines are edge-triggered on the reason STRING and `+%dt`
          -- counts down every tick, so the key drops the countdown: one line
          -- per shell that blocks this row, not one per tick.
          row.reject_key = "shell_will_hit:" .. hit.src
          if not bp.shell_hit then
            hit.mx, hit.my = row.mx, row.my
            bp.shell_hit = hit
            -- The overlay draws the man's PREDICTED walk, so it has to be the
            -- walk the gate actually simulated. Copied only in a debug build:
            -- it is a ~126-number table and it buys nothing at play time.
            if BRAIN_DEBUG_MODE then hit.walk = danger.lgm_shell_gate_walk(hit) end
          end
          -- A FORCED row that is only waiting out a shell HOLDS the man: the
          -- next candidate would be a whole trip somewhere else, and the
          -- forced job goes the first tick the shell is gone.
          if row.forced then
            bp.force_hold = "shell_will_hit"
            break
          end
        else
          winner = row
          break
        end
      end
    end
  end
  -- C.REPAIR_SPLIT_FALLBACK: note each repair row's refusal by tile, for the
  -- repair_pill split in goals.lua (M.split_fallback). Only while the man can
  -- be sent: with him out, no row is asked.
  if C.REPAIR_SPLIT_FALLBACK and can_send then
    local rd = state._bp_rdeny or {}
    state._bp_rdeny = rd
    for _, r in ipairs(rows) do
      if r.type == "topup" or r.type == "rebuild" then
        local k = r.my * 256 + r.mx
        if r == winner then
          rd[k] = nil
        elseif r.reject then
          rd[k] = { t = now, why = string.match(r.reject, "^[a-z_]+") or "?",
                    reason = r.reject }
        end
      end
    end
  end
  -- The force is on but its row is not the one going out this tick: say why,
  -- once per reason (edge-triggered), so a long wait is one line.
  if force and not (winner and winner.forced) then
    local why
    if not can_send then
      local job = state._bp_job
      if job then why = "man_out_on_" .. tostring(job.type)
      elseif info.man_status == C.LGM_DEAD then why = "man_dead"
      elseif info.inboat then why = "afloat"
      else why = "man_not_in_tank" end
    elseif bp.force_hold then
      why = bp.force_hold
    elseif force.step == "harvest" and not bp.force_harvest then
      why = "no_farm_row_ok"
    else
      local fr = nil
      for _, r in ipairs(rows) do
        if r.forced then fr = r; break end
      end
      why = fr and fr.reject and (fr.reject_key or fr.reject:match("^[a-z_]+"))
            or "none"
      if winner then why = why .. "+other_job_goes" end
    end
    bp.force_wait = why
    local wkey = string.format("%s:%s:%s", tostring(force.tid), force.step, why)
    if state._ping_force_wait ~= wkey then
      state._ping_force_wait = wkey
      print2(string.format(
        "PING_REPAIR_FORCE_WAIT t=%d pill=%d@(%d,%d) step=%s why=%s trees=%d%s",
        now, force.tid, force.mx, force.my, force.step, why, info.trees or 0,
        winner and string.format(" winner=%s@(%d,%d)", winner.type,
                                 winner.mx, winner.my) or ""))
    end
  else
    state._ping_force_wait = nil
  end

  -- One verdict line per tick. Not throttled: it is the single line that
  -- explains a tick's worth of builder-pool behaviour, and it is stripped from
  -- opt/ entirely.
  local n_ok = 0
  for _, r in ipairs(rows) do if not r.reject then n_ok = n_ok + 1 end end
  print2(string.format(
    "BUILDER_POOL t=%d owner=%s/%s%s elig=%s cands=%d ok=%d trees=%d/res=%d"
    .. " (base %d + pills %d + goal %d + sea %d) reserve_eta=%s(%s) under_fire=%s job=%s%s",
    now, bp.owner_kind, bp.owner_mode,
    bp.owner_sub and ("/" .. bp.owner_sub) or "",
    ok and "yes" or ("no: " .. tostring(reason)),
    #rows, n_ok, bp.trees, reserve, r_base, r_pills, r_goal, r_sea,
    tostring(bp.reserve_eta or "-"), tostring(bp.reserve_why or "-"),
    d.fire_age and string.format("%dt", d.fire_age) or "never",
    state._bp_job and string.format("%s@(%d,%d)/%s", state._bp_job.type,
      state._bp_job.mx, state._bp_job.my, state._bp_job.phase or "?") or "-",
    -- On the END of the line: the field order up to job= is fixed by
    -- tests/builder_pool_test.py's POOL_RE.
    (bp.reserve_waived and (" reserve_waived=" .. bp.reserve_waived) or "")
    .. (d.place_nodispatch_idle and " place_nodispatch_idle" or "")))

  -- BP_DENY: the row that WOULD have won had it not been rejected. One line,
  -- edge-triggered on (row, reason) so a 200-tick block is one line and not
  -- two hundred.
  if not winner and rows[1] then
    local top = rows[1]
    -- The key carries the eligibility verdict as well as the row's own reason,
    -- so a take that moves from plan_position to shoot_pill re-prints instead
    -- of staying silent behind an unchanged row-level reason.
    local key = string.format("%s:%d:%d:%s:%s", top.type, top.mx, top.my,
                              tostring(top.reject_key or top.reject
                                       or (can_send and "?" or "no_man")),
                              ok and "yes" or tostring(reason))
    if state._bp_deny_key ~= key then
      state._bp_deny_key = key
      -- `elig=` as well as `reason=`: the row names the FIRST thing that
      -- stopped it, which is deliberately its own most specific problem (a
      -- row with no wood should not read "mode_owned" -- fixing the mode
      -- would not send it). But then a pool-wide block is invisible on the
      -- deny line whenever any row also has a local problem, and "why is
      -- nothing happening during this take" is exactly the question the line
      -- exists to answer. Both, so the line is self-contained.
      -- trip is printed with its three legs beside it: a denial that turns on
      -- the walk (below_min_score, reserve, unreachable) is unreadable if the
      -- only number on the line is the total. pred= is where the return leg
      -- was walked to, or the tank's own tile.
      --
      -- The legs go on the END, after res=. The field ORDER up to there is
      -- fixed by tests/builder_pool_test.py's DENY_RE, which reads through to
      -- `res=(\d+)` -- inserting them between trip= and trees= stopped that
      -- regex matching at all, which read back as "the pool never denied
      -- anything" and failed variant C on a claim it had nothing to do with.
      print2(string.format(
        "BP_DENY t=%d job=%s target=(%d,%d) reason=%s elig=%s score=%.0f trip=%s"
        .. " trees=%d/%d res=%d out=%s build=%s back=%s pred=%s%s%s",
        now, top.type, top.mx, top.my,
        tostring(top.reject or (can_send and "none" or "no_man")),
        ok and "yes" or tostring(reason),
        top.score or 0, tostring(top.trip or "-"),
        info.trees or 0, top.trees_need or 0, reserve,
        tostring(top.out_ticks or "-"), tostring(top.build_ticks or "-"),
        tostring(top.back_ticks or "-"),
        top.pred_mx and string.format("(%d,%d)/%s", top.pred_mx, top.pred_my,
                                      tostring(top.pred_src or "-"))
                    or ("same/" .. tostring(top.pred_why or "-")),
        (top.wedge and (" wedge=" .. top.wedge) or "")
          .. (top.fwd and string.format(" fwd=%.2f", top.fwd) or ""),
        seed_tail(rows, top, true)))
    end
  elseif winner then
    state._bp_deny_key = nil
  end

  if winner then bp.dispatch = winner end
  if BRAIN_PROFILE then OPT.zone("bp", "dispatch"); OPT.zone_emit("bp") end
  return bp
end

-- -------------------------------------------------------------------------
-- rung — called from builder.decide() between Priority 1b and Priority 2.
-- Returns the build command, or nil. All the deciding already happened in
-- update(); this only turns the winner into an engine action and opens the
-- job + claim records, so there is exactly one place that issues LGM orders.
-- -------------------------------------------------------------------------
function M.rung(state, world, info, now)
  local bp = state._builder_pool
  if not bp or not bp.dispatch then return nil end
  local row = bp.dispatch
  local action = (row.type == "farm") and BUILDMODE_FARM or BUILDMODE_PBOX
  state._bp_job = {
    type = row.type, mx = row.mx, my = row.my, pill_id = row.id,
    phase = "outbound", claim_tick = now, dispatch_tick = now,
    eta = row.out_ticks, trip = row.trip,
    claim_eta_tick = now + (row.out_ticks or 0),
    arrive_tick = now + (row.out_ticks or 0),
    trees_at_dispatch = info.trees or 0,
    hp_at_dispatch = row.hp or 0,
    free_exempt = row.free_exempt,
    seeded = row.seeded,
    forced = row.forced,
    quick = row.quick,
  }
  -- C.SEND_STEER_DROP_ON_JOB_END: the send-steer lock this send made (the
  -- winner gate's danger.pill_send_check, this tick) belongs to the job.
  do
    local ss = state._send_steer
    if ss and ss.t0 == now and ss.site == "pool:" .. tostring(row.type) then
      state._bp_job.steer = ss
    end
  end
  if row.forced then
    print2(string.format(
      "PING_REPAIR_FORCE_DISPATCH t=%d step=%s job=%s target=(%d,%d) pill=%s"
      .. " from p%s hp=%s/%d dist=%.1f trees=%d score=%.0f (bp_raw %.0f +"
      .. " ping_force %s)",
      now, row.forced, row.type, row.mx, row.my, tostring(row.force_tid),
      tostring(row.force_by), tostring(row.force_hp), C.PILLS_MAX_HEALTH or 15,
      row.force_dist or 0, info.trees or 0, row.score or 0,
      row.raw_score or 0, tostring(row.force_bonus or "-")))
  end
  bp.job = state._bp_job
  bp.dispatch = nil
  -- REPAIR_CLAIM_TX: the repair claim allies will read on our next bpj.
  if BRAIN_DEBUG_MODE then
    if C.BUILDER_REPAIR_CLAIM_SHARE and row.type ~= "farm" then
      print2(string.format(
        "REPAIR_CLAIM_TX t=%d pill=(%d,%d) arrive=%d player=%s job=%s%s bpj=%s",
        now, row.mx, row.my, state._bp_job.arrive_tick,
        tostring(info.player_number), row.type, row.quick and " quick=1" or "",
        M.claim_advert(state, now)))
    end
  end
  local seed = state._bp_seed
  state._bp_seed = nil
  -- Feeder bookkeeping. A seeded repair is still a repair as far as the rest
  -- of the brain is concerned: init.lua clears the goal on _repair_dispatched
  -- (the LGM finishes autonomously) and uses _repair_dispatch_eta for the
  -- lgmd advert's precise walk-sim ETA. Emitting REPAIR_DISPATCH_FIRED here
  -- keeps ONE dispatch record for a repair however it was fed.
  if row.seeded and seed and seed.src then
    state._repair_dispatched   = true
    state._repair_dispatch_eta = row.out_ticks
    print2(string.format(
      "REPAIR_DISPATCH_FIRED t=%d pill=(%d,%d) action=BUILDMODE_PBOX eta=%d goal=%s hit_age=%s",
      now, row.mx, row.my, row.out_ticks or 0,
      (state.goal and state.goal.kind) or "?",
      seed.uf_age and tostring(seed.uf_age) or "-"))
  end
  -- The chips inside the (...) already carry out{}/build{}/back{}/pred{} (and
  -- wedge{} on a farm row) -- M.score_terms is the one place that string is
  -- built. The legs are repeated in plain key=value form after front= as well,
  -- because that half of the line is what the arena tests and a grep read, and
  -- the field ORDER up to front= is fixed by tests/repair_priority_test.py's
  -- DISP_RE -- so this goes on the end and nothing moves.
  print2(string.format(
    "BP_DISPATCH t=%d job=%s target=(%d,%d)%s score=%.0f (%s)%s"
    .. " eta=%s trip=%s trees=%d-%d front=%d owner=%s/%s claim=%d"
    .. " out=%s build=%s back=%s pred=%s%s%s",
    now, row.type, row.mx, row.my,
    row.seeded and (" seeded_by=" .. tostring(row.seeded)) or "",
    row.score or 0, M.score_terms(row), row.linear and " [linear]" or "",
    tostring(row.out_ticks or "-"), tostring(row.trip or "-"),
    info.trees or 0, row.trees_need or 0, row.front_dist or -1,
    bp.owner_kind, bp.owner_mode, now,
    tostring(row.out_ticks or "-"), tostring(row.build_ticks or "-"),
    tostring(row.back_ticks or "-"),
    row.pred_mx and string.format("(%d,%d)/%s", row.pred_mx, row.pred_my,
                                  tostring(row.pred_src or "-"))
                or ("same/" .. tostring(row.pred_why or "-")),
    (row.wedge and (" wedge=" .. row.wedge) or "")
      .. (row.fwd and string.format(" fwd=%.2f", row.fwd) or "")
      .. (row.free_exempt and (" why=" .. row.free_exempt) or ""),
    -- The seeded row, when the man went somewhere ELSE: the goal asked for a
    -- job and a better-scoring one won, which is exactly what
    -- BUILDER_POOL_SEEDED_COMPETES is for. `seeded_by=` is already up beside
    -- target= when the winner IS the seeded row, so it is not repeated here.
    seed_tail(bp.rows or {}, row, false)
      .. (row.forced and (" forced=" .. row.forced) or "")
      .. (row.quick and " quick=1" or "")
      .. (row.chase and string.format(" chase=%s@(%s,%s) back_old=%s back_chase=%s",
                                      row.chase, tostring(row.chase_x), tostring(row.chase_y),
                                      tostring(row.back_meet), tostring(row.back_ticks)) or "")))
  -- QUICK_REPAIR_SEND: one searchable line when the quick repair of a take
  -- blocker (C.QUICK_REPAIR_ON_TAKE) actually sends the builder.
  if row.quick then
    print2(string.format(
      "QUICK_REPAIR_SEND t=%d pill=(%d,%d) hp=%d job=%s out=%s trees=%d-%d goal=%s side=%s"
      .. " kill=%s T_kill=%s%s",
      now, row.mx, row.my, row.hp or 0, row.type, tostring(row.out_ticks or "-"),
      info.trees or 0, row.trees_need or 0, (state.goal and state.goal.kind) or "?",
      (state.goal and state.goal._repair_swerve_dir
       and state.goal._repair_swerve_dir.mx == row.mx and state.goal._repair_swerve_dir.my == row.my)
        and (state.goal._repair_swerve_dir.dir > 0 and "L" or "R") or "-",
      -- run_c7: say when the send rests on a PREDICTED kill of the target
      -- (our shells in the air plus our next shots), not a dead target.
      tostring(state._quick_repair and state._quick_repair.kill_src or "-"),
      tostring(state._quick_repair and state._quick_repair.t_kill or "-"),
      (state._quick_repair and state._quick_repair.kill_src ~= "dead")
        and " (predicted kill: target still alive)" or ""))
  end
  -- BP_PRED: the ROUTE the return leg was priced against, tile by tile, on the
  -- one tick it actually decided something. The trip on the dispatch line is
  -- only hand-checkable if the reader can see the path pred{} was read off --
  -- "the tank will be at (129,126)" means nothing without "because it is
  -- driving 123 -> 124 -> ... -> 131 and that tile is 71 ticks along it".
  -- One line per dispatch, never per tick, and built INSIDE the print2 call so
  -- lua_strip takes the whole thing (route_str included) out of opt/.
  print2(string.format(
    "BP_PRED t=%d job=%s target=(%d,%d) src=%s horizon=%s pred=%s wp=%s/%s"
    .. " chain=%s route=%s",
    now, row.type, row.mx, row.my, tostring(row.pred_src or "-"),
    tostring(row.pred_horizon or "-"),
    row.pred_mx and string.format("(%d,%d)", row.pred_mx, row.pred_my)
                or ("same/" .. tostring(row.pred_why or "-")),
    tostring(row.pred_route_i or 0), tostring(row.pred_route_n or 0),
    tostring(state._bp_route and state._bp_route.chain_src or "-"),
    route_str(state._bp_route)))
  return { x = row.mx, y = row.my, action = action }
end

-- Panel section (pool_grid JSON, section BUILDER_POOL_PANEL_IDX): built by
-- pool_render.bp_panel_section from the capture of state._builder_pool.
M.panel_section = PR.bp_panel_section

-- -------------------------------------------------------------------------
-- Map overlay for the SHELL GATE refusal — the picture of the arithmetic in
-- danger.lgm_shell_gate, and nothing the gate did not compute:
--
--   * the man's PREDICTED walk, as the polyline of the exact per-tick
--     positions the gate walked (cpf_lgm_walk_path), not a straight line to
--     the target and not the route he would eventually take -- only the first
--     LGM_SHELL_PREDICT_TICKS of it, because that is all the gate looked at;
--   * a red ring of LGM_SHELL_KILL_RADIUS_WU (128 WU = half a tile) at the
--     predicted IMPACT POINT, which is the engine's own blast radius (the
--     lgm_blast_shape rule's shape: a box for the Mac Bolo box, a 144 WU
--     ring for the equivalent area circle), plus a
--     line from it to where the man is predicted to be standing at that tick;
--   * a label naming the shell's source and the tick offset, the same two
--     facts the reject string carries.
--
-- Only drawn while the gate is actually refusing (it lives on bp.shell_hit,
-- which is rebuilt each tick), and the walk polyline only in a debug build,
-- because that is the only build that copies the walk.
-- -------------------------------------------------------------------------
function M.draw_shell_gate(state, info)
  local bp = state._builder_pool
  local hit = bp and bp.shell_hit
  if not hit then return end
  local ix, iy = hit.sx / 256.0, hit.sy / 256.0
  local lx, ly = hit.lx / 256.0, hit.ly / 256.0
  if hit.walk and hit.walk_n and hit.walk_n > 1 then
    local px = hit.walk[1] / 256.0
    local py = hit.walk[2] / 256.0
    for i = 2, hit.walk_n do
      local nx = hit.walk[i * 2 - 1] / 256.0
      local ny = hit.walk[i * 2] / 256.0
      viz.line("builder_pool_shell_gate", px, py, nx, ny, 255, 200, 90, 150)
      px, py = nx, ny
    end
  end
  -- The kill area, at the impact point, in the engine's own units: the
  -- lgm_blast_shape rule's circle, or its box, stopped at pill_range. A
  -- circle cut to pill_range is a circle of that radius. The box is a box
  -- while pill_range reaches its corners; with pill_range under its half
  -- side it is the pill_range circle (reach gives that radius); between
  -- the two it is the box and the pill_range circle together (the area is
  -- inside both).
  local reach = U.lgm_open_blast_reach() / 256.0
  local half = C.LGM_BLAST_MAC_BOX_HALF_WU or 128
  local pr = U.lgm_open_blast_limit()
  if U.lgm_blast_shape() == 1 and not (pr and pr < half) then
    local x0, y0, x1, y1 = ix - reach, iy - reach, ix + reach, iy + reach
    viz.line("builder_pool_shell_gate", x0, y0, x1, y0, 255, 70, 70, 230)
    viz.line("builder_pool_shell_gate", x1, y0, x1, y1, 255, 70, 70, 230)
    viz.line("builder_pool_shell_gate", x1, y1, x0, y1, 255, 70, 70, 230)
    viz.line("builder_pool_shell_gate", x0, y1, x0, y0, 255, 70, 70, 230)
    if pr and pr * pr < 2 * (half - 1) * (half - 1) then
      viz.circle("builder_pool_shell_gate", ix, iy, pr / 256.0, 255, 70, 70, 230)
    end
  else
    viz.circle("builder_pool_shell_gate", ix, iy, reach, 255, 70, 70, 230)
  end
  viz.line("builder_pool_shell_gate", ix, iy, lx, ly, 255, 70, 70, 200)
  viz.text("builder_pool_shell_gate", ix, iy - 0.8,
    string.format("shell %s ends %s at +%dt -> kills the man", tostring(hit.src),
                  tostring(hit.how), hit.t or 0),
    "center", 255, 90, 90, 240)
end

-- -------------------------------------------------------------------------
-- Map overlay for the ACTIVE job: a line from the tank to the target, a ring
-- on the target, and the ETA label. Matches the code exactly -- the ring is on
-- the tile the job record names, the line starts at the tank (the man's start
-- AND end point, which is what the trip cost is measured over), and the label
-- carries the same phase/eta the panel's active line shows.
-- -------------------------------------------------------------------------
function M.draw(state, info)
  M.draw_shell_gate(state, info)
  local job = state._bp_job
  if not job then return end
  local r, g, bcol = 120, 220, 255            -- pale blue: the man's own errands
  if job.phase == "working" then r, g, bcol = 120, 255, 120 end
  if job.phase == "returning" then r, g, bcol = 200, 200, 120 end
  local tfx, tfy = info.tankx / 256.0, info.tanky / 256.0
  viz.line("builder_pool_job", tfx, tfy, job.mx + 0.5, job.my + 0.5, r, g, bcol, 160)
  viz.circle("builder_pool_job", job.mx + 0.5, job.my + 0.5, 0.6, r, g, bcol, 220)
  viz.text("builder_pool_job", job.mx + 0.5, job.my - 0.9,
    string.format("%s %s eta=%st", job.type, job.phase or "?",
                  tostring(job.eta or "-")),
    "center", r, g, bcol, 240)
  -- The leashes the discovery actually used, so the overlay cannot claim a
  -- radius the code does not. TWO of them since 2026-09-05: repair rows reach
  -- BUILDER_POOL_REPAIR_LEASH (green, outer) and the farm row keeps
  -- BUILDER_POOL_LEASH (blue). Only one circle is drawn when they are equal
  -- (preset=keel), which is the honest picture of that configuration.
  local tmx = bit.rshift(info.tankx, 8)
  local tmy = bit.rshift(info.tanky, 8)
  local farm_leash = C.BUILDER_POOL_LEASH or 8
  local rep_leash  = M.repair_leash()
  viz.circle("builder_pool_leash", tmx + 0.5, tmy + 0.5,
             farm_leash, 90, 140, 200, 70)
  if rep_leash ~= farm_leash then
    viz.circle("builder_pool_leash", tmx + 0.5, tmy + 0.5,
               rep_leash, 120, 210, 140, 70)
  end
end

return M
