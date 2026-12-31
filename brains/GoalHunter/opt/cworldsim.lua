local bit = require('bitcompat')
-- =========================================================================
-- cworldsim.lua -- C-accelerated forward world state simulator
--
-- Wraps the C world simulator engine for use by Lua brains. Each brain
-- instance gets its own isolated simulator with its own state.
--
-- QUICK START:
--   local wsim = require("cworldsim")
--   wsim.configure()                     -- load terrain speeds (once)
--   wsim.snapshot(world, info, path)     -- populate sim from current state
--   local r = wsim.run(300)              -- simulate up to 300 ticks
--   print(r.damage, r.killed)            -- check predicted outcome
--
-- The simulator predicts:
--   - Armor damage from hostile/neutral pills along a path
--   - Pill anger escalation and crossfire between adjacent pills
--   - Shell knockback pushing tank into slow terrain
--   - LGM survival when dispatched mid-path
-- =========================================================================

local C = require("constants")

local M = {}

-- Default terrain speeds (matching cpathfinder.lua / constants.lua)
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

-- The table configure() sends; live_physics.lua scales it for live rules.
M.DEFAULTS = { terrain_speed = DEFAULT_TERRAIN_SPEED }

--- Configure terrain speeds (call once at brain open).
--- @param opts table|nil  Optional overrides: opts.terrain_speed = { [type] = speed }
function M.configure(opts)
  opts = opts or {}
  local ts = opts.terrain_speed or {}
  for type, speed in pairs(DEFAULT_TERRAIN_SPEED) do
    wsim_set_terrain_speed(type, ts[type] or speed)
  end
  for type, speed in pairs(ts) do
    if DEFAULT_TERRAIN_SPEED[type] == nil then
      wsim_set_terrain_speed(type, speed)
    end
  end
end

-- The knob fixes last sent with wsim_set_fixes. A clear keeps them in the
-- C sim, so they are sent again only when a knob value changes.
local pushed_fixes = nil

--- Send the world sim knob fixes (WSIM_DRIVE_WHILE_SLIDING,
--- WSIM_HIT_FULL_DIST, WSIM_HIT_FAR_FRAC) when they change. An older exe
--- without wsim_set_fixes keeps the old model.
function M.push_fixes()
  local set = rawget(_G, "wsim_set_fixes")
  if type(set) ~= "function" then return end
  local d = C.WSIM_DRIVE_WHILE_SLIDING and true or false
  local f = C.WSIM_HIT_FULL_DIST or 0
  local r = C.WSIM_HIT_FAR_FRAC or 0
  -- WSIM_PILL_COOLDOWN_STEP (2026-12-06): the engine's +1 a cooldown.
  local cs = C.WSIM_PILL_COOLDOWN_STEP and true or false
  -- WSIM_OWN_PILLS_SOLID (2026-12-16): the route rejoin after a push.
  local rj = C.WSIM_OWN_PILLS_SOLID and true or false
  local p = pushed_fixes
  if p and p[1] == d and p[2] == f and p[3] == r and p[4] == cs and p[5] == rj then return end
  set({ drive_while_sliding = d, hit_full_dist = f, hit_far_frac = r,
        pill_cooldown_step = cs, route_rejoin = rj })
  pushed_fixes = { d, f, r, cs, rj }
end

--- Forget what was sent (tests; a new sim).
function M.reset_fixes()
  pushed_fixes = nil
end

--- WSIM_CAPTURE_EXIT_MAX: the capture sim path. The incoming path ends ON
--- the pill square (the pickup is instant): a path that ends next to it
--- gets the pill square added. Then the exit leg: the incoming squares
--- again in reverse, at most max_exit, back to the path start (the tank
--- square too when it is next to the first waypoint). No square is made up.
--- The C sim stops the exit leg when the tank is out of range of every pill
--- that fired at it (wsim_set_exit_start).
---
--- @param path     table   flat {x1,y1,x2,y2,...}, after the tank square
--- @param smx      number  tank square
--- @param smy      number
--- @param pmx      number  pill square
--- @param pmy      number
--- @param max_exit number  most exit squares
--- @param cap      number|nil most waypoints in the result (default 250)
--- @return table the new flat path, number incoming waypoints (the exit
---   start for set_exit_start), number exit squares (0 = no exit leg)
function M.capture_exit_path(path, smx, smy, pmx, pmy, max_exit, cap)
  cap = cap or 250
  local out = {}
  local n = 0
  local np = math.floor(#(path or {}) / 2)
  for i = 1, np do
    if n >= cap then break end
    out[2 * n + 1] = path[2 * i - 1]
    out[2 * n + 2] = path[2 * i]
    n = n + 1
  end
  local function next_to(ax, ay, bx, by)
    return math.abs(ax - bx) <= 1 and math.abs(ay - by) <= 1
  end
  if n == 0 then return out, 0, 0 end
  if out[2 * n - 1] ~= pmx or out[2 * n] ~= pmy then
    -- Onto the pill only from the square next to it, and only with room.
    if n >= cap or not next_to(out[2 * n - 1], out[2 * n], pmx, pmy) then
      return out, n, 0
    end
    out[2 * n + 1] = pmx
    out[2 * n + 2] = pmy
    n = n + 1
  end
  local incoming = n
  local added = 0
  for i = incoming - 1, 1, -1 do
    if added >= max_exit or n >= cap then break end
    out[2 * n + 1] = out[2 * i - 1]
    out[2 * n + 2] = out[2 * i]
    n = n + 1
    added = added + 1
  end
  if added < max_exit and n < cap and smx and smy
     and not (out[1] == smx and out[2] == smy)
     and not (smx == pmx and smy == pmy)
     and next_to(out[1], out[2], smx, smy) then
    out[2 * n + 1] = smx
    out[2 * n + 2] = smy
    n = n + 1
    added = added + 1
  end
  return out, incoming, added
end

--- WSIM_PLACE_SEND_POINT: the place sim path, cut at the builder's send
--- point. Mirrors builder.set_mode (place_pill_strategic, "coverage"
--- trigger): a square sends when its leash distance to the drop square is
--- <= max_dist and either <= send_dist or the square itself is covered.
--- The tank's own square is asked first, then the path in order; the path
--- ends on the first square that sends. Pure: the caller passes the tests.
---
--- @param path      table    flat {x1,y1,x2,y2,...}, after the tank square
--- @param smx       number   tank square
--- @param smy       number
--- @param gmx       number   drop square
--- @param gmy       number
--- @param covered   function (mx, my) -> true when a hostile pill covers it
--- @param ldist     function (x1, y1, x2, y2) -> leash distance
--- @param send_dist number   PLACE_COVERAGE_SEND_DIST
--- @param max_dist  number   PLACE_DISPATCH_MAX_DIST
--- @return table the path (cut, or the same table when no square sends),
---   number|nil the waypoint it ends on (0 = the tank square, nil = no cut)
function M.place_send_path(path, smx, smy, gmx, gmy, covered, ldist, send_dist, max_dist)
  local function sends(x, y)
    local d = ldist(x, y, gmx, gmy)
    if d > max_dist then return false end
    return d <= send_dist or covered(x, y)
  end
  if sends(smx, smy) then return { smx, smy }, 0 end
  local np = math.floor(#(path or {}) / 2)
  for i = 1, np do
    if sends(path[2 * i - 1], path[2 * i]) then
      if i == np then return path, i end
      local out = {}
      for k = 1, 2 * i do out[k] = path[k] end
      return out, i
    end
  end
  return path, nil
end

--- The goal pool damage cost with an exit leg:
--- (damage - exit_damage) x weight + exit_damage x weight x exit_weight.
--- exit_damage 0 gives damage x weight, the old cost.
function M.damage_cost(damage, exit_damage, weight, exit_weight)
  exit_damage = exit_damage or 0
  if exit_damage == 0 then return damage * weight end
  return (damage - exit_damage) * weight + exit_damage * weight * (exit_weight or 1)
end

--- WSIM_CAPTURE_EXIT_MULT: the capture sim path with no exit leg, onto
--- the pill square (capture_exit_path with no exit squares).
--- @return table the path, number exit start (always 0), number exit squares (0)
function M.capture_in_path(path, smx, smy, pmx, pmy, cap)
  local out = M.capture_exit_path(path, smx, smy, pmx, pmy, 0, cap)
  return out, 0, 0
end

--- WSIM_CAPTURE_TRIM_BEHIND: the route without the squares we already
--- passed. A Dijkstra trace starts at the square the flood ran from, which
--- can be one or two squares behind the tank. When our square is not on the
--- route, the first squares go while a later one is next to the tank. Only
--- the first `look` squares count, so a route that loops back near us is
--- not cut short.
--- @return table path (the same table when nothing goes)
function M.trim_behind(path, tmx, tmy, look)
  local n = math.floor(#path / 2)
  local first = 1
  for i = 1, math.min(n, look or 4) do
    if path[2 * i - 1] == tmx and path[2 * i] == tmy then return path end
    if math.max(math.abs(path[2 * i - 1] - tmx), math.abs(path[2 * i] - tmy)) <= 1 then
      first = i
    end
  end
  if first == 1 then return path end
  local out = {}
  for k = 2 * first - 1, 2 * n do out[#out + 1] = path[k] end
  return out
end

--- WSIM_CAPTURE_REAL_MOTION: real speed and turn for the next capture
--- sim run (after M.snapshot), or both off again (on = false).
function M.set_capture_motion(on, info)
  if on then
    M.set_real_speed(true, info)
    M.set_real_turn(true, info)
  else
    M.set_real_turn(false)
    M.set_real_speed(false)
  end
end

--- WSIM_CAPTURE_ENGAGED_PILLS: while on, M.snapshot marks a live hostile
--- or neutral pill as engaged (its first shot is due at once) when its
--- range covers our tank AND it shot at us in the last
--- WSIM_CAPTURE_ENGAGED_WINDOW brain ticks (M.fire_seen). Its first sim
--- shot then comes at its fire interval minus the ticks since that shot.
--- Every hostile or neutral pill in a capture sim also takes the engine's
--- anger rule (M.anger_steps: one halving a hit, +1 each cooldown after). The capture sims turn it on
--- before the snapshot and off after the run.
M.capture_engaged = false
M.capture_engaged_now = 0
M.last_engaged = 0   -- engaged pills in the last snapshot (debug lines)
M.fire_seen = {}     -- pill id -> brain tick of its newest shot at our tank
function M.set_capture_engaged(on, now)
  M.capture_engaged = on and true or false
  M.capture_engaged_now = now or 0
end

--- Stamp M.fire_seen for each pill that has a shell in the air coming at
--- our tank: a hostile or neutral shell whose closest approach is inside
--- danger.shells_incoming_near's scan ring (SWERVE_SHELL_NEAR_WU), and whose
--- back-ray starts on that pill (src_fn = perception.shell_source_class).
--- Call it once a brain tick.
--- @return number stamps made
function M.note_pill_fire(world, info, now, danger_mod, src_fn)
  if not (info and info.objects and info.tankx and danger_mod and src_fn) then return 0 end
  -- pcall: a hand-made info.objects (unit tests) may carry a shell with no
  -- info field, which shells_incoming_near cannot read.
  local ok, _, detail = pcall(danger_mod.shells_incoming_near, info, info.tankx, info.tanky, nil)
  if not ok then return 0 end
  local n = 0
  local pills = world and world.pills
  local spd = C.SHELL_SPEED or 32
  for _, d in ipairs(detail or {}) do
    local cls, pid = src_fn(world, { x = d.sx, y = d.sy, direction = d.dir, info = 0 })
    if pid and (cls == "epill" or cls == "npill") then
      -- The shot's tick: the shell has flown from the pill square's centre
      -- at SHELL_SPEED WU a brain tick. Keep the newest shot.
      local t = now
      local pm = pills and pills[pid]
      if pm and pm.mx then
        local dx = d.sx - (pm.mx * 256 + 128)
        local dy = d.sy - (pm.my * 256 + 128)
        t = now - math.floor(math.sqrt(dx * dx + dy * dy) / spd)
      end
      local old = M.fire_seen[pid]
      if not old or t > old or old > now then M.fire_seen[pid] = t end
      n = n + 1
    end
  end
  return n
end

--- WSIM_CAPTURE_SEEN_RELOAD: pill pm's reload gap now and its last shot
--- tick, or nil when we never saw two shots. The engine cools a pill by +1
--- each pill_cooldown_ticks (pillbox.c), so the gap we saw grows by that
--- since the last shot we saw, up to pill_attack_ticks.
function M.seen_reload(pm, now, cool, slow)
  local gap, last = pm._pf_gap, pm._pf_last
  if not (gap and last) or gap < 1 or now < last then return nil end
  gap = gap + math.floor((now - last) / (cool or 32))
  if gap >= (slow or 100) then return nil end
  return gap, last
end

--- True when pill id shot at us inside the engaged window of `now`.
function M.pill_fired_recently(id, now)
  local t = M.fire_seen[id]
  return t ~= nil and now - t >= 0 and now - t <= (C.WSIM_CAPTURE_ENGAGED_WINDOW or 100)
end

--- The engine's anger for world pill pm at brain tick now: the hits it
--- took (halvings) and the brain ticks since the last one. world.lua adds
--- PILL_ANGER_BUMP a hit and takes 1 / PILL_ANGER_DECAY off each tick after
--- it, so the anger at the last hit = anger + since / PILL_ANGER_DECAY, and
--- the hits = that / PILL_ANGER_BUMP, rounded. A calm pill = 0 hits.
--- @return number steps, number since_hit
function M.anger_steps(pm, now)
  local anger = pm.anger or 0
  local last = pm.last_hit_tick or 0
  if anger <= 0 or last <= 0 or now < last then return 0, 0 end
  local since = now - last
  local at_hit = anger + since / (C.PILL_ANGER_DECAY or 3000)
  local steps = math.floor(at_hit / (C.PILL_ANGER_BUMP or 0.3333) + 0.5)
  if steps < 0 then steps = 0 end
  return steps, since
end

--- Brain ticks since pill id last shot at us, or nil when that shot is
--- older than WSIM_CAPTURE_ENGAGED_WINDOW (or there is none).
function M.pill_since_shot(id, now)
  if not M.pill_fired_recently(id, now) then return nil end
  return now - M.fire_seen[id]
end

--- True when the pill at square (mx, my) can shoot our tank where it
--- stands now: pillbox range (PILLBOX_RANGE_WU, euclidean, inclusive) from
--- the pill square's centre.
function M.pill_covers_tank(mx, my, info)
  local tx, ty = info.tankx, info.tanky
  if not (tx and ty) then return false end
  local dx = mx * 256 + 128 - tx
  local dy = my * 256 + 128 - ty
  local r = C.PILLBOX_RANGE_WU or 2048
  return dx * dx + dy * dy <= r * r
end

--- WSIM_CAPTURE_SHELLS_IN_AIR: damage from hostile or neutral shells
--- already in the air that will hit our tank (danger.shells_incoming_near
--- threat flag), TANK_SHELL_DAMAGE each. The world sim has no shells.
--- @return number damage, number hits
function M.shells_in_air_damage(info, danger_mod)
  if not (info and info.objects and danger_mod and danger_mod.shells_incoming_near) then
    return 0, 0
  end
  local _, detail = danger_mod.shells_incoming_near(info, info.tankx, info.tanky,
    C.SWERVE_HIT_RADIUS_WU or 160)
  local hits = 0
  for _, d in ipairs(detail or {}) do
    if d.threat then hits = hits + 1 end
  end
  return hits * (C.TANK_SHELL_DAMAGE or 5), hits
end

--- Mark where the exit leg starts: waypoints 1..n are the incoming path.
--- Call it after snapshot (a snapshot clears it). An older exe without
--- wsim_set_exit_start runs the whole path as one drive.
function M.set_exit_start(n)
  local set = rawget(_G, "wsim_set_exit_start")
  if type(set) == "function" then set(n or 0) end
end

--- Populate the simulator from the current world state.
--- Call this before wsim.run().
---
--- @param world     table    World state (world.pills)
--- @param info      table    BrainInfo from think()
--- @param path      table    Array of {x=mx, y=my} waypoints
--- @param attack_pill_idx number|nil  Pill index we're shooting at, or nil
function M.snapshot(world, info, path, attack_pill_idx)
  wsim_clear()
  M.push_fixes()

  -- Add hostile/neutral pills with current anger
  local pill_sim_idx = 0
  M.last_engaged = 0
  M.last_seen_reload = 0
  M.last_sight_reload = 0
  for id, pm in pairs(world.pills) do
    if (pm.owner == "hostile" or pm.owner == "neutral") and pm.health > 0 then
      local owner = (pm.owner == "neutral") and 0xFF or 0xFE
      local anger = pm.anger or 0
      -- WSIM_CAPTURE_ENGAGED_PILLS: engaged = sim ticks since its last shot
      -- at us (a number, the reload phase), else false. A sim tick is a
      -- brain tick (one game tick, 20 ms). steps / since_hit = the engine's
      -- anger rule (M.anger_steps) for every pill in a capture sim.
      local engaged, steps, since_hit = false, nil, nil
      if M.capture_engaged then
        steps, since_hit = M.anger_steps(pm, M.capture_engaged_now)
        if M.pill_covers_tank(pm.mx, pm.my, info) then
          engaged = M.pill_since_shot(id, M.capture_engaged_now) or false
        end
      end
      -- WSIM_CAPTURE_SEEN_RELOAD (REFIT sweepwall, 2026-12-21): the reload
      -- gap we saw (danger.note_pill_fire: p._pf_gap) beats the anger
      -- proxy when it is shorter. Another tank (or a script) can anger a
      -- pill; our hit count cannot see that, our eyes can.
      if M.capture_engaged and C.WSIM_CAPTURE_SEEN_RELOAD then
        local lpx = rawget(package.loaded, "danger") and package.loaded.danger._LPX or {}
        local gap, last = M.seen_reload(pm, M.capture_engaged_now,
          lpx.pill_cooldown_ticks, lpx.pill_attack_ticks)
        if gap then
          local A = lpx.pill_attack_ticks or 100
          local Mn = lpx.pill_attack_min_ticks or 6
          local rule = A
          if steps and steps > 0 then
            rule = math.max(Mn, math.floor(A / 2 ^ math.min(steps, 15)))
              + math.floor((since_hit or 0) / (lpx.pill_cooldown_ticks or 32))
            if rule > A then rule = A end
          end
          if gap < rule and A > Mn then
            anger = (A - gap - 0.5) / (A - Mn)
            steps, since_hit = nil, nil
          end
          if engaged == false and M.pill_covers_tank(pm.mx, pm.my, info)
             and M.capture_engaged_now - last <= (C.WSIM_CAPTURE_ENGAGED_WINDOW or 100) then
            engaged = M.capture_engaged_now - last
          end
          M.last_seen_reload = (M.last_seen_reload or 0) + 1
        end
      end
      -- WSIM_CAPTURE_SIGHT_RELOAD (REFIT sweepwall, 2026-12-21): a pill
      -- that sees our tank now and has not shot at us yet started its
      -- reload on the tick it first saw us (pillbox.c: justSeen, reload =
      -- 0; world.track_tank_sight), not on the sim's first tick. Without
      -- this, the probe at brain t=265 in refit_sweepwall_on (a2) gave #6
      -- a fresh 100-tick reload; #6 had seen p0 since t~145 and hit at 302.
      if M.capture_engaged and C.WSIM_CAPTURE_SIGHT_RELOAD and engaged == false
         and pm._tank_seen_since and M.pill_covers_tank(pm.mx, pm.my, info) then
        local lpx = rawget(package.loaded, "danger") and package.loaded.danger._LPX or {}
        local since = M.capture_engaged_now - pm._tank_seen_since
        if since > 0 then
          engaged = math.min(since, lpx.pill_attack_ticks or 100)
          M.last_sight_reload = (M.last_sight_reload or 0) + 1
        end
      end
      wsim_add_pill(pm.mx, pm.my, pm.health, anger, owner, id, engaged, steps, since_hit)
      if engaged then M.last_engaged = M.last_engaged + 1 end
      -- Track mapping: if this is the attack target, record the sim index
      if attack_pill_idx and id == attack_pill_idx then
        wsim_set_attack_target(pill_sim_idx)
      end
      pill_sim_idx = pill_sim_idx + 1
    end
  end

  -- WSIM_OWN_PILLS_SOLID: our own and allied live pills on the map are
  -- walls to our sim tank, as in the engine. A pill in a tank is not.
  if C.WSIM_OWN_PILLS_SOLID then
    local add_solid = rawget(_G, "wsim_add_solid")
    if type(add_solid) == "function" then
      for _, pm in pairs(world.pills) do
        if pm.owner == "friendly" and (pm.health or 0) > 0
           and not (pm.in_tank or pm.carrier or pm._synth_carry) then
          add_solid(pm.mx, pm.my)
        end
      end
    end
  end

  -- Add our tank
  wsim_add_tank(info.tankx, info.tanky, info.direction, info.speed,
                true, info.player_number,
                (info.armour or 0) + (M.zero_armour_lives and 1 or 0))

  -- Add visible enemy tanks (hostile only)
  if info.objects then
    for _, obj in ipairs(info.objects) do
      if obj.type == OBJECT_TANK and (bit.band(obj.info, OBJECT_HOSTILE)) ~= 0 then
        -- Use default 40 armor for unknown enemy tanks
        wsim_add_tank(obj.x, obj.y, obj.direction or 0, obj.speed or 0,
                      false, 0xFE, 40)
      end
    end
  end

  -- Set path
  if path and #path > 0 then
    wsim_set_path(path)
  end
end

--- Run the simulation.
--- @param max_ticks number|nil  Maximum ticks to simulate (default 300)
--- @return table  Result with fields: armour, damage, dwell_damage, ticks,
---                arrival, killed, truncated, lgm_survived, lgm_arrival,
---                lgm_death, pills
---                `truncated` = the sim ran out of ticks instead of reaching
---                a natural end. That means UNKNOWN, not safe: a low
---                `damage` on a truncated run proves nothing.
function M.run(max_ticks)
  local r = wsim_run(max_ticks or 300)
  if M.zero_armour_lives and r then
    -- Take the extra point from M.snapshot off again: 0 = alive, -1 = dead.
    if r.armour then r.armour = r.armour - 1 end
    for _, h in ipairs(r.hits or {}) do
      if h.armour then h.armour = h.armour - 1 end
    end
  end
  return r
end

--- C.WSIM_ZERO_ARMOUR_LIVES: the engine kills a tank only when a hit
--- is bigger than its armour (tank.c tankApplyDamage), so a tank at 0 is
--- alive. The C sim stops at armour <= 0. While this is on, M.snapshot gives
--- our tank one more point and M.run takes it off the result, so the sim
--- calls a run lethal exactly when the engine does. Set it before
--- M.snapshot and clear it after M.run.
--- @param on boolean
function M.set_zero_armour_lives(on)
  M.zero_armour_lives = on and true or nil
end

--- Our tank's track from the last run (C.LGM_SHELL_HULL_TRACK): out[2t-1],
--- out[2t] are its world x, y at the end of sim tick t, t = 1 .. n, at most
--- max_ticks (the C sim keeps 64). `out` is filled in place when given.
--- Returns n and the table. An older exe without wsim_our_track gives 0.
--- @param max_ticks number|nil  most ticks wanted (default 64)
--- @param out table|nil  reused output table
--- @return number n, table out
function M.our_track(max_ticks, out)
  local f = rawget(_G, "wsim_our_track")
  if type(f) ~= "function" then return 0, out or {} end
  return f(max_ticks or 64, out)
end

--- The same track, up to the whole builder trip (the C sim keeps
--- WSIM_TRACK_LONG_MAX, 288, src/bolo/internal/brain_worldsim.h): for the
--- builder pill shot prediction (C.BUILDER_HOLD_UNDER_PILL_FIRE) only.
--- An older exe without wsim_our_track_long gives 0.
--- @param max_ticks number  most ticks wanted
--- @param out table|nil  reused output table
--- @return number n, table out
function M.our_track_long(max_ticks, out)
  local f = rawget(_G, "wsim_our_track_long")
  if type(f) ~= "function" then return 0, out or {} end
  return f(max_ticks, out)
end

--- Real speed for our tank in the next run (C.LGM_SHELL_HULL_TRACK): it
--- starts at info.speed and speeds up or slows down at the engine's rates
--- (tank.c tankAccel + the tankMoveUnified residual move) instead of
--- moving at terrain speed from tick 1. Call after M.snapshot: its
--- wsim_clear turns it off, so the next caller gets the old model. Rates
--- from info.rules and info.mods.accel; nil or 0 takes the classic rule.
--- An older exe without wsim_set_real_speed keeps the old model.
--- @param on boolean
--- @param info table|nil  BrainInfo (rules, mods)
--- @return boolean true when the exe has it
function M.set_real_speed(on, info)
  local set = rawget(_G, "wsim_set_real_speed")
  if type(set) ~= "function" then return false end
  if not on then set(false); return true end
  local r = info and info.rules
  local m = info and info.mods
  local pct = (m and type(m.accel) == "number" and m.accel > 0) and m.accel or 100
  local acc = (r and r.tank_accel_rate or 0) * pct / 100
  local dec = (r and r.tank_decel_rate or 0) * pct / 100
  set(true, acc, dec, r and r.tank_min_move or 0)
  return true
end

-- Real turn (wsim_set_real_turn, the builder send steer): with real speed
-- on, our tank turns toward each waypoint at the terrain's turn rate (the
-- live rules, the tank's turn modifier) and moves on its 16-way heading.
-- false = the old straight model. Returns false without the C function.
local TURN_RULE = {
  [C.T_RIVER] = "turn_river", [C.T_SWAMP] = "turn_swamp", [C.T_CRATER] = "turn_crater",
  [C.T_ROAD] = "turn_road", [C.T_FOREST] = "turn_forest", [C.T_RUBBLE] = "turn_rubble",
  [C.T_GRASS] = "turn_grass", [C.T_BOAT] = "turn_boat", [C.T_DEEPSEA] = "turn_deep_sea",
  [C.T_REFBASE] = "turn_refuel_base",
}
local turn_rates = {}
function M.set_real_turn(on, info)
  local set = rawget(_G, "wsim_set_real_turn")
  if type(set) ~= "function" then return false end
  if not on then set(false); return true end
  local r = info and info.rules
  local m = info and info.mods
  local pct = (m and type(m.turn) == "number" and m.turn > 0) and m.turn or 100
  -- A c-sim tick is a brain tick, and the tank turns twice the rule rate
  -- in one (measured, p1 arena 2026-12-11: 2 bradians a brain tick on
  -- grass, where the rule is 1).
  pct = pct * 2
  if r and r.turn_grass then
    for i = 0, 15 do turn_rates[i] = TURN_RULE[i] and r[TURN_RULE[i]] or 0 end
    set(true, pct, turn_rates)
  else
    set(true, pct)
  end
  -- steering.lua's turn speed cap (non-plow, cruise): past U.TURN_CAP_START
  -- bradians of heading error the top speed ramps from the cruise cap down
  -- to U.TURN_CAP_FLOOR over U.TURN_CAP_RAMP more (C: WSIM_TURN_CAP_RAMP).
  -- Speeds in WU a tick (info.speed / 4).
  local cap = rawget(_G, "wsim_set_turn_cap")
  if type(cap) == "function" then
    local U = require("util")
    cap(U.nav_turn_cap(C.NAV_CRUISE_SPEED, C.NAV_TURN_CRUISE_SPEED) / 4,
        U.TURN_CAP_START, U.TURN_CAP_FLOOR / 4)
  end
  return true
end

-- Hold keys (wsim_set_hold_keys, C.BUILDER_SEND_GOAL_END_TRACK): in the
-- next run our tank holds fixed keys instead of driving a path (turn: -1
-- left, 0 none, 1 right; accel: 1 accelerate, 0 none, -1 brake), with the
-- engine's building nudge. Call after M.snapshot and M.set_real_speed (it
-- uses their rates); the next snapshot turns it off. The brake rate from
-- info.rules (0 takes the classic rule). Returns false without the C
-- function.
function M.set_hold_keys(on, turn, accel, info)
  local set = rawget(_G, "wsim_set_hold_keys")
  if type(set) ~= "function" then return false end
  if not on then set(false); return true end
  local r = info and info.rules
  set(true, turn or 0, accel or 0, r and r.tank_brake_rate or 0)
  return true
end

-- Thin pass-through wrappers

function M.clear()
  wsim_clear()
end

function M.add_pill(mx, my, health, anger, owner, pill_id)
  wsim_add_pill(mx, my, health, anger, owner, pill_id)
end

function M.add_tank(wx, wy, dir, speed, is_ours, owner, armour)
  wsim_add_tank(wx, wy, dir, speed, is_ours, owner, armour)
end

function M.set_path(path)
  wsim_set_path(path)
end

function M.set_attack_target(pill_index)
  wsim_set_attack_target(pill_index)
end

function M.set_lgm(dispatch_tick, dest_mx, dest_my, speed)
  wsim_set_lgm(dispatch_tick, dest_mx, dest_my, speed or 4)
end

--- Keep simulating for `ticks` after the tank reaches the end of its path,
--- with the tank standing still on the destination tile and taking FULL
--- shell damage (no moving-target discount). Answers "can I survive the
--- drive AND the job I drove there to do?".
---
--- Must be called AFTER M.snapshot() -- snapshot clears the sim, which
--- resets the dwell back to 0. 0 = stop on arrival (the default).
--- @param ticks number|nil  Ticks to stand at the destination
function M.set_dwell(ticks)
  wsim_set_dwell(ticks or 0)
end

function M.set_terrain_speed(type, speed)
  wsim_set_terrain_speed(type, speed)
end

return M
