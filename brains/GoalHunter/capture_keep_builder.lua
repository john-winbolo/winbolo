-- capture_keep_builder.lua -- C.CAPTURE_KEEP_BUILDER (2026-12-13, Andrew).
--
-- Andrew: "when on capture_pill and within 2.5 euclidean tiles of the dead
-- pill, reject all tree harvests and reject all road builds that are just
-- 'cleanups' unless that the current tile or the nav's next tile is (as
-- those would help in speedy capture_pill) -- but otherwise, we want to keep
-- the builder in tank so that in case a panic build becomes necessary, the
-- builder is there. Oh, harvests are allowed if there's not enough trees to
-- build at least one pillbox."
--
-- Andrew 2026-12-13 (later): "yes for neutral and enemy, no for ally unless
-- any enemy tank is within shooting range."
--
-- Active: goal kind capture_pill, the tank (world / 256, tile units) within
-- C.CAPTURE_KEEP_BUILDER_R Euclidean tiles of the pill square's CENTRE
-- (goal.mx + 0.5, goal.my + 0.5), and
--   * the target is NOT a team pill (a dead enemy or neutral pill): always;
--   * the target IS a team pill (goal.reposition, or the world.pills record
--     has owner "friendly" / "allied"): only while an enemy tank this bot
--     sees this tick (state.perc.enemy_tanks, real sightings, no ghosts) is
--     within C.TANK_COMBAT_ENGAGE_RANGE tiles (gun range, 7) of our tank,
--     Euclidean, world units -- the same test base_shield_v2.verdict uses.
-- Team-pill test: world.pills[goal.target_id] (or the pill on the goal
-- square). world.lua classifies every deployed team pill (ours or an ally's)
-- as "friendly", from the engine's alliance-aware owner bits, and the engine
-- keeps the owner on a dead pill.
-- While active:
--   * a harvest (BUILDMODE_FARM) is refused unless trees < one new pill
--     (PILL_PLACE_TREE_COST = LGM_COST_PILLNEW = 4);
--   * a road (BUILDMODE_ROAD) is refused unless its square is the tank's
--     square or the nav's next square (state.pf.next_mx / next_my). A river
--     road that is step 1 of a wall (cmd.wall_step) is a wall build: kept.
--   * everything else (walls, pills, mines, panic builds) goes as before.
-- Gate points: builder.decide (every send of the builder ends there) and
-- builder_pool's row check (a farm row is rejected there, so the pool picks
-- another job instead of a farm that decide would throw away).
local C      = require("constants")
local bit    = require("bit")
local print2 = require("print2")

local M = {}

-- The pill-count floor: below it a harvest still goes.
local function tree_floor()
  return C.PILL_PLACE_TREE_COST or 4
end
M.tree_floor = tree_floor

-- team_pill: is the goal's target our own or an ally's pill? A reposition
-- always is. Otherwise world.pills[g.target_id] first; when that is missing
-- or on another square, the pill on the goal square. No record: not a team
-- pill.
function M.team_pill(world, g)
  if g.reposition then return true end
  local pills = world and world.pills
  if not (pills and g.mx and g.my) then return false end
  local p = g.target_id and pills[g.target_id]
  if not (p and p.mx == g.mx and p.my == g.my) then
    p = nil
    for _, q in pairs(pills) do
      if q.mx == g.mx and q.my == g.my and not q.in_tank then p = q; break end
    end
  end
  return p ~= nil and (p.owner == "friendly" or p.owner == "allied")
end

-- enemy_in_range: is an enemy tank this bot sees this tick within gun range
-- (C.TANK_COMBAT_ENGAGE_RANGE tiles, Euclidean) of our tank?
function M.enemy_in_range(state, info)
  local perc = state.perc
  local et = perc and perc.enemy_tanks
  if not et then return false end
  local r = (C.TANK_COMBAT_ENGAGE_RANGE or 7) * 256
  local r2 = r * r
  for i = 1, #et do
    local e = et[i]
    if e.wx and e.wy then
      local dx, dy = e.wx - info.tankx, e.wy - info.tanky
      if dx * dx + dy * dy <= r2 then return true end
    end
  end
  return false
end

-- on, dist: is the rule live this tick, and the tank's Euclidean distance
-- (tiles) to the pill square's centre (nil when the goal is not capture_pill
-- or the rule is off for a team pill). world defaults to state.world.
function M.eval(state, info, world)
  if not C.CAPTURE_KEEP_BUILDER then return false, nil end
  local g = state and state.goal
  if not (g and g.kind == "capture_pill" and g.mx and g.my) then return false, nil end
  if not (info and info.tankx and info.tanky) then return false, nil end
  if M.team_pill(world or state.world, g) and not M.enemy_in_range(state, info) then
    return false, nil
  end
  local dx = info.tankx / 256.0 - (g.mx + 0.5)
  local dy = info.tanky / 256.0 - (g.my + 0.5)
  local d = math.sqrt(dx * dx + dy * dy)
  return d <= (C.CAPTURE_KEEP_BUILDER_R or 2.5), d
end

-- update: M.eval once a tick (cached on state._ckb), with one on / off log
-- line per change. Returns on.
function M.update(state, info, now, world)
  local s = state._ckb
  if not s then s = { on = false }; state._ckb = s end
  if s.tick == now and s.tick ~= nil then return s.on end
  local on, d = M.eval(state, info, world)
  s.tick, s.dist = now, d
  if on ~= s.on then
    local g = state.goal
    print2(string.format("CAPTURE_KEEP_BUILDER %s t=%d pill=(%s,%s) dist=%s r=%.2f trees=%d",
      on and "on" or "off", now or 0,
      tostring(g and g.mx), tostring(g and g.my),
      d and string.format("%.2f", d) or "-", C.CAPTURE_KEEP_BUILDER_R or 2.5,
      (info and info.trees) or 0))
    s.on = on
    s.logged = nil
  end
  return on
end

-- One reject line per job kind per active spell.
local function note(state, now, kind, detail)
  local s = state._ckb
  if not s then return end
  s.logged = s.logged or {}
  if s.logged[kind] then return end
  s.logged[kind] = true
  print2(string.format("CAPTURE_KEEP_BUILDER reject t=%d kind=%s dist=%s %s",
    now or 0, kind, s.dist and string.format("%.2f", s.dist) or "-", detail or ""))
end
M._note = note

-- harvest_ok: may a harvest go now (the trees floor)?
local function harvest_ok(info)
  return (info.trees or 0) < tree_floor()
end

-- road_ok: is the road square the tank's square or the nav's next square?
local function road_ok(state, info, x, y)
  if x == bit.rshift(info.tankx, 8) and y == bit.rshift(info.tanky, 8) then return true end
  local pf = state.pf
  if pf and pf.next_mx and pf.next_mx >= 0 and x == pf.next_mx and y == pf.next_my then
    return true
  end
  return false
end

-- reject: the reason ("harvest" / "road_cleanup") builder.decide refuses
-- cmd for, or nil. Calls M.update itself.
function M.reject(state, info, now, cmd, world)
  if not M.update(state, info, now, world) then return nil end
  if not (cmd and cmd.action and cmd.x and cmd.y) then return nil end
  if cmd.action == BUILDMODE_FARM then
    if harvest_ok(info) then return nil end
    note(state, now, "harvest", string.format("target=(%d,%d) trees=%d >= %d",
      cmd.x, cmd.y, info.trees or 0, tree_floor()))
    return "harvest"
  end
  if cmd.action == BUILDMODE_ROAD then
    if cmd.wall_step then return nil end
    if road_ok(state, info, cmd.x, cmd.y) then return nil end
    local pf = state.pf
    note(state, now, "road_cleanup", string.format(
      "target=(%d,%d) site=%s tank=(%d,%d) next=(%s,%s) trees=%d",
      cmd.x, cmd.y, tostring(cmd.site or "-"),
      bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8),
      tostring(pf and pf.next_mx), tostring(pf and pf.next_my), info.trees or 0))
    return "road_cleanup"
  end
  return nil
end

-- pool_reject: the reject string for a builder_pool farm row, or nil.
function M.pool_reject(state, info, now, row, world)
  if not (row and row.type == "farm") then return nil end
  if not M.update(state, info, now, world) then return nil end
  if harvest_ok(info) then return nil end
  note(state, now, "harvest", string.format("site=pool_farm target=(%d,%d) trees=%d >= %d",
    row.mx or -1, row.my or -1, info.trees or 0, tree_floor()))
  return string.format("capture_keep_builder(harvest, trees %d >= %d)",
    info.trees or 0, tree_floor())
end

-- The sea plan substates whose builder job is the plan (builder.set_mode): free_trip_block
-- lets them out under C.CAPTURE_FREE_SEA_JOBS.
M.SEA_JOBS = { seek_trees = true, lay_mine = true, build_boat = true }

-- C.CAPTURE_FREE_NO_BUILDER_TRIPS (2026-12-16, wsim capture REFIT, hvm16
-- g02 bot0 t=7751): while the goal is a free capture (goal capture_pill and
-- the free check passed for its square: state.capture_route[my*256+mx].free_t
-- set), the builder starts no new trip of any kind (farm, road, repair,
-- pill, mine). Only a builder in the tank is held: a builder already out
-- keeps all his protection (keep-out, cover, pickup) as before. The hold
-- ends when the goal changes (the pill is picked up) or the free verdict
-- goes. Returns the reject string, or nil.
function M.free_trip_block(state, info)
  if not (C.CAPTURE_FREE_NO_BUILDER_TRIPS and C.CAPTURE_FREE_PILL_WSIM) then
    return nil
  end
  if info and info.man_status ~= nil and info.man_status ~= C.LGM_INTANK then
    return nil
  end
  local g = state and state.goal
  if not (g and g.kind == "capture_pill" and g.mx and g.my) then return nil end
  -- C.CAPTURE_FREE_SEA_JOBS: the sea plan's own jobs (gather, mine, boat)
  -- are the capture itself, not a side trip.
  if C.CAPTURE_FREE_SEA_JOBS and g.sea and M.SEA_JOBS[g.substate or ""] then
    return nil
  end
  -- C.CAPTURE_FREE_TRIP_REPAIR_HP: the pool let a low-hp topup through
  -- (builder_pool row.free_exempt); its own send is not a side trip.
  -- A topup job sent the tick before the free check passed (m40 t=51-82:
  -- the send was refused a tick later and the job aborted) goes too.
  local low_hp = C.CAPTURE_FREE_TRIP_REPAIR_HP or 0
  if low_hp > 0 then
    local d = state._builder_pool and state._builder_pool.dispatch
    local j = state._bp_job
    if (d and d.free_exempt) or (j and j.phase == "outbound" and (j.free_exempt
        or (j.type == "topup" and (j.hp_at_dispatch or 99) <= low_hp))) then
      return nil
    end
  end
  local cr = state.capture_route
  local fe = cr and cr[g.my * 256 + g.mx]
  if not (fe and fe.free_t) then return nil end
  return string.format("capture_free_no_trips(#%s free since %d)",
    tostring(g.target_id), fe.free_t)
end

return M
