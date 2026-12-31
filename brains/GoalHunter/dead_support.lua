-- =========================================================================
-- dead_support.lua -- C.DEFEND_DEAD_SUPPORT and C.DEFEND_SWEEP_HEAT
-- (Andrew, 2026-12-14; hvm9 g18 pill #14, arena g18p14).
--
-- Both run heat volleys through attack.lua's heat machinery
-- (heat_volley_start / heat_volley_continue / heat_pill_fire: hit counting,
-- miss allowance, ATTACK_TANK_HEAT_MAX_TICKS, the retry latch, the self
-- stamp). The volley lives on state._ds_g, not on the goal, so it runs under
-- any goal; steering.M.steer calls M.steer before steer_core and uses its
-- keys while a volley runs.
--
-- 1. SUPPORT HEAT (C.DEFEND_DEAD_SUPPORT). builder.alarm_support_bg places a
--    support pill for the dead pill of a running dead-pill defend
--    (M.note_send). When that pill is up and the builder is back in the tank,
--    the tank shoots it at most DEFEND_DEAD_SUPPORT_HEAT_SHOTS times (min
--    with the attack_tank heat rules: gun range, clear LOS, MIN_HP / hp cap,
--    MAX_FRAC anger, retry). Never while an enemy is shooting it (its own
--    hits anger it). Then state._ds_repair asks builder_pool.repair_feeder
--    to seed a top-up of that pill.
-- 2. SWEEP HEAT (C.DEFEND_SWEEP_HEAT). A sweep = a visible enemy tank driving
--    in fast to pick up one of our (or an allied) DEAD pills: speed >=
--    DEFEND_SWEEP_MIN_SPEED, its heading ray passes the pill (perp <=
--    max(LGM_DEST_PERP_WU, along x tan(LGM_DEST_PERP_DEG))), its distance is
--    falling, and it is within DEFEND_DEAD_PILL_ENEMY_TILES of the pill. Own
--    view only. Then heat one of our LIVE pills that covers the dead pill or
--    the run-in path (PILL_FIRE_RANGE), in our gun range with clear LOS, and
--    passing the heat limits. Best = most path points covered, then least
--    anger, then more hp, then lower id. A second pill only when the first
--    volley was capped short of the max heat.
-- 3. SUPPORT SPOT (C.DEFEND_DEAD_SUPPORT, M.place_pick; Andrew: "start
--    building pills in the best spots regardless of pill designation. things
--    can always get moved later"). The support tile is picked only for how
--    well it defends the dead pill, not by the placement scan: no front/back
--    category, no quotas, no held picks. Candidates: tiles within
--    DEFEND_DEAD_SUPPORT_MAX_DIST of the dead pill (Andrew, 2026-12-14:
--    "build it closer to the spot in green"), placeable, not the dead
--    pill's own square, not the pending tile, not forest (a harvest trip
--    first, then a second trip), place_tile_check passes (path
--    danger), no enemy tank inside its keep-out radius. Best = most enemy
--    run-in path points covered (every enemy tank in our view, its straight
--    line to the dead pill, the last DEFEND_DEAD_PILL_ENEMY_TILES of it),
--    then nearest the dead pill, then the shortest builder trip. The best
--    tile that also passes the leash (ALARM_SUPPORT_BG_LEASH) and the rest
--    of builder_keepout.refused (walk, trip limit / trip_race) is placed
--    now. When the best tile overall fails only those, the dead-pill defend
--    moves its stay spot next to it (state._ds_approach, goals
--    defend_stay_spot "support_approach"; log DEAD_SUPPORT_APPROACH).
--    Every carried pill goes: alarm_support keeps the dead pill triggered
--    with support, and the next pick skips the pending tile.
--    DEFEND_DEAD_SUPPORT_KEEPOUT false: the keep-out is skipped for this
--    send. builder.alarm_support_bg places it (builder reach, leash). REPO
--    never moves a support pill while the dead-pill defend runs
--    (goals.defend_dead_wins_pass).
-- Logs: DEFEND_DEAD_SUPPORT, SWEEP_HEAT, PLACE_DEAD_SUPPORT, DEAD_SUPPORT_APPROACH. No C port: the C brain files have
-- no heat or builder code.
-- =========================================================================
local C = require("constants")
local U = require("util")
local print2 = require("print2")

local M = {}

local function A() return require("attack") end

-- Goal kinds a volley never runs under (escape or builder-rescue steering).
local NO_VOLLEY = { take_cover = true, rescue_lgm = true, kill_mine = true }
local function excluded(goal)
  local k = goal and goal.kind
  if not k then return false end
  return NO_VOLLEY[k] or k:sub(1, 4) == "flee"
end

local function container(state)
  local g = state._ds_g
  if not g then
    g = { kind = "dead_support" }
    state._ds_g = g
  end
  return g
end

local function live_friendly_at(world, mx, my)
  local lst = world.pill_at and world.pill_at[my * 256 + mx]
  if not lst then return nil end
  for _, e in ipairs(lst) do
    local p = e.pill
    if p and p.owner == "friendly" and (p.health or 0) > 0 and not p.in_tank then
      return e.id, p
    end
  end
  return nil
end

-- builder.alarm_support_bg sent the builder to place on (mx, my) for alarm
-- entry a (a.dead = the dead-pill defend's pill).
function M.note_send(state, mx, my, a)
  if not (C.DEFEND_DEAD_SUPPORT and a and a.dead) then return end
  state._ds_pending = { mx = mx, my = my, dead_id = a.id, tick = state.tick or 0 }
  state._ds_pick = nil   -- the next pick skips this tile (all carried pills go)
end

-- The dead-pill defend's pill (id, p) or nil.
local function dead_defend(state, world)
  local id = require("alarm_support").dead_defend_id(state, world)
  return id, id and world.pills[id] or nil
end

-- ── Support pill bookkeeping, every tick ─────────────────────────────────
function M.track(state, world, info, now)
  local pd = state._ds_pending
  if pd then
    local pid, p = live_friendly_at(world, pd.mx, pd.my)
    if pid then
      state._ds_sup = state._ds_sup or {}
      state._ds_sup[pid] = { mx = p.mx, my = p.my, dead_id = pd.dead_id, placed = now }
      state._ds_pending = nil
      print2(string.format("DEFEND_DEAD_SUPPORT t=%d placed pill#%s@(%d,%d) for dead pill#%s hp=%d -> heat %d shots, then repair",
        now, tostring(pid), p.mx, p.my, tostring(pd.dead_id), p.health or 0,
        C.DEFEND_DEAD_SUPPORT_HEAT_SHOTS or 4))
    elseif now - pd.tick > (C.DEFEND_DEAD_PILL_RECENT_TICKS or 1500) then
      state._ds_pending = nil
    end
  end
  local rp = state._ds_repair
  if rp then
    local p = world.pills[rp.pid]
    local why
    if not p or p.owner ~= "friendly" or (p.health or 0) <= 0 or p.in_tank then why = "pill_gone"
    elseif (p.health or 0) >= (C.PILLS_MAX_HEALTH or 15) then why = "full" end
    if why then
      print2(string.format("DEFEND_DEAD_SUPPORT t=%d repair pill#%s end (%s) hp=%s",
        now, tostring(rp.pid), why, p and tostring(p.health) or "-"))
      state._ds_repair = nil
    end
  end
end

-- ── Support spot pick (builder.alarm_support_bg) ─────────────────────────
-- Run-in path points for every enemy tank in our view: one per tile on its
-- straight line to the dead pill, only the part within
-- DEFEND_DEAD_PILL_ENEMY_TILES of the pill.
local function runin_points(state, dp)
  local ets = state.perc and state.perc.enemy_tanks
  local pts, nE = {}, 0
  if not ets then return pts, 0 end
  local px, py = dp.mx + 0.5, dp.my + 0.5
  local R = C.DEFEND_DEAD_PILL_ENEMY_TILES or 8
  for _, et in ipairs(ets) do
    local ex = et.wx and et.wx / 256.0 or (et.mx and et.mx + 0.5)
    local ey = et.wy and et.wy / 256.0 or (et.my and et.my + 0.5)
    if ex and ey then
      nE = nE + 1
      local d = math.sqrt((px - ex) ^ 2 + (py - ey) ^ 2)
      local n = math.max(1, math.ceil(d))
      for k = 0, n do
        local f = k / n
        local x, y = ex + (px - ex) * f, ey + (py - ey) * f
        if (x - px) ^ 2 + (y - py) ^ 2 <= R * R then pts[#pts + 1] = { x, y } end
      end
    end
  end
  return pts, nE
end

-- One close tile's keep-out verdict from the tank's square now: nil = clear,
-- "ko_target" (an enemy tank within its radius of the tile), "ko_path" (of
-- the walk) or "ko_trip" (the trip limit / trip race). The same checks as
-- builder_keepout.refused, split so the log names the part that refused.
-- C.DEFEND_DEAD_SUPPORT_KEEPOUT false: always nil.
local function ko_why(state, info, mx, my)
  if not C.DEFEND_DEAD_SUPPORT_KEEPOUT or not C.BUILDER_ENEMY_TANK_KEEPOUT then return nil end
  local KO = require("builder_keepout")
  local fx, fy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  local hit = KO.check(state, info, mx, my, fx, fy)
  if hit then return hit.on == "target" and "ko_target" or "ko_path" end
  local th = KO.trip(state, info, mx, my)
  if th and th.refuse then return "ko_trip" end
  return nil
end
M._ko_why = ko_why   -- unit tests

-- Returns pk = { mx, my, id = dead pill id, dead = true, cov, npts, trip,
-- d_dead } or nil. Cached per tank square and enemy squares for
-- PLACE_FRONT_FALLBACK_PICK_CACHE_TICKS (the placement pick cache, 25).
-- C.DEFEND_DEAD_SUPPORT_MAX_DIST (Andrew, 2026-12-14: "build it closer"):
-- only tiles within MAX_DIST of the dead pill. Rank: most run-in coverage,
-- then nearest the dead pill, then the shortest trip, then my, mx. A tile
-- the builder cannot be sent to from here (beyond ALARM_SUPPORT_BG_LEASH,
-- or refused by the keep-out walk / trip limit) is not dropped: when it is
-- the best tile, state._ds_approach asks the dead-pill defend to move its
-- stay spot next to it (goals.defend_stay_spot, support_approach), and pk
-- is the best tile that can be placed now (nil = none). A tile with an
-- enemy tank inside its keep-out radius is refused (ko_target) and is no
-- approach target. The pending tile (sent, not up yet) is skipped.
function M.place_pick(state, world, info, now)
  if not C.DEFEND_DEAD_SUPPORT then return nil end
  local did, dp = dead_defend(state, world)
  if not did then state._ds_pick = nil; state._ds_approach = nil; return nil end
  if (info.carried_pills or 0) < 1 then state._ds_approach = nil; return nil end
  local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  local ek = {}
  for _, et in ipairs(state.perc and state.perc.enemy_tanks or {}) do
    ek[#ek + 1] = string.format("%s:%s,%s", tostring(et.id), tostring(et.mx), tostring(et.my))
  end
  local pd = state._ds_pending
  local key = string.format("%s|%d,%d|%s|%d|%s", tostring(did), tmx, tmy, table.concat(ek, ";"),
                            info.carried_pills or 0, pd and string.format("%d,%d", pd.mx, pd.my) or "-")
  local ca = state._ds_pick
  if ca and ca.key == key and now - ca.tick < (C.PLACE_FRONT_FALLBACK_PICK_CACHE_TICKS or 25) then
    if state._ds_approach then state._ds_approach.tick = now end
    return ca.pk
  end
  local pts, nE = runin_points(state, dp)
  local fr = C.PILL_FIRE_RANGE or 8
  local fr2 = fr * fr
  local ar = math.min(C.ALARM_SUPPORT_RADIUS or 6, C.DEFEND_DEAD_SUPPORT_MAX_DIST or 4)
  local leash = C.ALARM_SUPPORT_BG_LEASH or 11
  local B = require("builder")
  local rej = {}
  local function bump(k) rej[k] = (rej[k] or 0) + 1 end
  local cands = {}
  for dy = -ar, ar do
    for dx = -ar, ar do
      local mx, my = dp.mx + dx, dp.my + dy
      local d2 = dx * dx + dy * dy
      if d2 == 0 or d2 > ar * ar then
        -- the dead pill's square (its rebuild) or outside the close zone
      elseif d2 > fr2 then bump("no_cover_dead")
      elseif pd and pd.mx == mx and pd.my == my then bump("pending")
      elseif not U.is_placeable(mx, my, world) then bump("not_placeable")
      -- A forest tile is a harvest trip, then a second place trip (g18p14
      -- s6: (126,135) HARVEST_SET t=766, back t=1200, the resume denied;
      -- no support pill when p3 swept #14). Never a support tile.
      elseif U.ttype(mx, my) == C.T_FOREST then bump("forest")
      else
        local why = B.place_tile_check(state, world, info, mx, my, now)
        if why then bump(why)
        else
          local cov = 0
          for i = 1, #pts do
            local ex, ey = pts[i][1] - (mx + 0.5), pts[i][2] - (my + 0.5)
            if ex * ex + ey * ey <= fr2 then cov = cov + 1 end
          end
          cands[#cands + 1] = { mx = mx, my = my, cov = cov,
                                trip = U.leash_dist(tmx, tmy, mx, my),
                                d_dead = math.sqrt(d2) }
        end
      end
    end
  end
  table.sort(cands, function(a, b)
    if a.cov ~= b.cov then return a.cov > b.cov end
    if a.d_dead ~= b.d_dead then return a.d_dead < b.d_dead end
    if a.trip ~= b.trip then return a.trip < b.trip end
    if a.my ~= b.my then return a.my < b.my end
    return a.mx < b.mx
  end)
  -- Best tile overall (the approach target) and best tile placeable now.
  -- No cap on the checks: in g18p14 (s2, t=766) the 8 best tiles were all
  -- refused (enemy p3 6 tiles off) and the pick gave up with 61 left.
  local pk, ap
  for i = 1, #cands do
    local c = cands[i]
    local why = ko_why(state, info, c.mx, c.my)
    if why == "ko_target" then bump(why)
    else
      if why == nil and c.trip > leash then why = "leash" end
      if why then bump(why) end
      if not ap then ap = c; ap.why = why end
      if not why then
        pk = { mx = c.mx, my = c.my, id = did, dead = true, cov = c.cov,
               npts = #pts, trip = c.trip, d_dead = c.d_dead }
        break
      end
    end
  end
  -- The best tile needs the tank closer: ask the defend to move.
  if ap and ap.why then
    state._ds_approach = { mx = ap.mx, my = ap.my, dead_id = did, tick = now,
                           why = ap.why, trip = ap.trip, d_dead = ap.d_dead, cov = ap.cov }
  else
    state._ds_approach = nil
  end
  state._ds_pick = { key = key, tick = now, pk = pk }
  local rk = {}
  for k, v in pairs(rej) do rk[#rk + 1] = string.format("%s=%d", k, v) end
  table.sort(rk)
  local apx = state._ds_approach
  local aps = apx and string.format(" approach=(%d,%d){%s trip=%.1f d_dead=%.1f cov=%d}",
                                    apx.mx, apx.my, apx.why, apx.trip, apx.d_dead, apx.cov) or ""
  local lk = (pk and string.format("%d,%d", pk.mx, pk.my) or ("none|" .. table.concat(rk, ",")))
             .. aps
  if state._ds_pick_log ~= lk then
    state._ds_pick_log = lk
    if pk then
      print2(string.format("PLACE_DEAD_SUPPORT t=%d dead=pill#%s@(%d,%d) tile=(%d,%d) cov=%d/%d enemies=%d trip=%.1f d_dead=%.1f max_dist=%d carry=%d cands=%d rejected{%s}%s -> pick",
        now, tostring(did), dp.mx, dp.my, pk.mx, pk.my, pk.cov, pk.npts, nE, pk.trip,
        pk.d_dead, ar, info.carried_pills or 0, #cands, table.concat(rk, " "), aps))
    else
      print2(string.format("PLACE_DEAD_SUPPORT t=%d dead=pill#%s@(%d,%d) tank=(%d,%d) max_dist=%d carry=%d cands=%d rejected{%s}%s -> none",
        now, tostring(did), dp.mx, dp.my, tmx, tmy, ar, info.carried_pills or 0, #cands,
        table.concat(rk, " "), aps))
    end
  end
  return pk
end

-- ── Support heat: the candidate, or nil + why ────────────────────────────
function M.support_cand(state, world, info, now, los_fn)
  if not C.DEFEND_DEAD_SUPPORT or not state._ds_sup then return nil, "none" end
  local did, dp = dead_defend(state, world)
  if not did then return nil, "no_dead_defend" end
  local ids = {}
  for pid, e in pairs(state._ds_sup) do
    if not e.heated and e.dead_id == did then ids[#ids + 1] = pid end
  end
  if #ids == 0 then return nil, "none" end
  table.sort(ids)
  if info.man_status ~= C.LGM_INTANK then return nil, "builder_out", ids[1] end
  local E = A().defend_heat_enemy(state, dp)
  if not E then return nil, "no_enemy", ids[1] end
  for _, pid in ipairs(ids) do
    local sp = world.pills[pid]
    if not sp or sp.owner ~= "friendly" or (sp.health or 0) <= 0 then
      state._ds_sup[pid] = nil
    else
      local engaged = A().defend_heat_engaged(sp, now)
      local _, rows = A().defend_heat_pick(state, world, info, pid, E, engaged,
                                           now, los_fn, true, { no_near_cap = true })
      for _, r in ipairs(rows) do
        if r.id == pid then
          if r.reason then return nil, r.reason, pid end
          local cap = C.DEFEND_DEAD_SUPPORT_HEAT_SHOTS or 4
          if r.shots > cap then r.shots = cap end
          return r, "ok", pid
        end
      end
    end
  end
  return nil, "no_row"
end

-- ── Sweep detection ──────────────────────────────────────────────────────
-- Returns sw = { dead_id, dp, E, speed, along, perp, tol, d_now, d_old } for
-- the closest sweep, or nil.
function M.sweep_detect(state, world)
  if not C.DEFEND_SWEEP_HEAT then return nil end
  local ets = state.perc and state.perc.enemy_tanks
  if not ets or #ets == 0 or not world.pills then return nil end
  local ids = {}
  for id, p in pairs(world.pills) do
    if (p.owner == "friendly" or p.owner == "allied") and (p.health or 0) <= 0
       and not (p.in_tank or p.carrier or p._synth_carry) and p.mx and p.my then
      ids[#ids + 1] = id
    end
  end
  if #ids == 0 then return nil end
  table.sort(ids)
  local r_wu = (C.DEFEND_DEAD_PILL_ENEMY_TILES or 8) * 256
  local vmin = C.DEFEND_SWEEP_MIN_SPEED or 8
  local pw   = C.LGM_DEST_PERP_WU or 96
  local ptan = math.tan(math.rad(C.LGM_DEST_PERP_DEG or 3))
  local best
  for _, id in ipairs(ids) do
    local p = world.pills[id]
    local pwx, pwy = U.m2w(p.mx), U.m2w(p.my)
    for _, et in ipairs(ets) do
      if not et.ghost and et.wx then
        local dx, dy = pwx - et.wx, pwy - et.wy
        local d_now = math.sqrt(dx * dx + dy * dy)
        local vx, vy = et.vx or 0, et.vy or 0
        local sp = math.sqrt(vx * vx + vy * vy)
        local ox, oy = et.p3x or et.p2x or et.p1x, et.p3y or et.p2y or et.p1y
        if d_now <= r_wu and sp >= vmin and ox then
          local along = (dx * vx + dy * vy) / sp
          local perp  = math.abs(dx * vy - dy * vx) / sp
          local tol   = math.max(pw, along * ptan)
          local odx, ody = pwx - ox, pwy - oy
          local d_old = math.sqrt(odx * odx + ody * ody)
          if along > 0 and perp <= tol and d_now < d_old
             and (best == nil or d_now < best.d_now) then
            best = { dead_id = id, dp = p, E = et, speed = sp, along = along,
                     perp = perp, tol = tol, d_now = d_now, d_old = d_old }
          end
        end
      end
    end
  end
  return best
end

-- Path points (tile centres) from the sweeper to the dead pill, both ends
-- included: one per tile of distance.
local function path_points(sw)
  local ex, ey = sw.E.wx / 256.0, sw.E.wy / 256.0
  local px, py = sw.dp.mx + 0.5, sw.dp.my + 0.5
  local n = math.max(1, math.ceil(math.sqrt((px - ex) ^ 2 + (py - ey) ^ 2)))
  local pts = {}
  for k = 0, n do
    local f = k / n
    pts[#pts + 1] = { ex + (px - ex) * f, ey + (py - ey) * f }
  end
  return pts
end

-- Score every friendly live pill for sweep sw. Returns the sorted list of
-- qualifying rows (best first) and the reject reasons (id -> why).
function M.sweep_pick(state, world, info, sw, now, los_fn, skip)
  local _, rows = A().defend_heat_pick(state, world, info, nil, sw.E, false, now,
                                       los_fn, true, { no_near_cap = true, any_role = true })
  local pts = path_points(sw)
  local r = C.PILL_FIRE_RANGE or 8
  local r2 = r * r
  local ok, rej = {}, {}
  for _, row in ipairs(rows) do
    local p = row.pill
    local cx, cy = p.mx + 0.5, p.my + 0.5
    local cov = 0
    for i = 1, #pts do
      local dx, dy = pts[i][1] - cx, pts[i][2] - cy
      if dx * dx + dy * dy <= r2 then cov = cov + 1 end
    end
    row.cov, row.npts = cov, #pts
    if skip and skip[row.id] then rej[row.id] = "done_this_sweep"
    elseif cov == 0 then rej[row.id] = "no_cover"
    elseif row.reason then rej[row.id] = row.reason
    else ok[#ok + 1] = row end
  end
  table.sort(ok, function(a, b)
    if a.cov ~= b.cov then return a.cov > b.cov end
    if a.anger ~= b.anger then return a.anger < b.anger end
    if a.hp ~= b.hp then return a.hp > b.hp end
    return a.id < b.id
  end)
  return ok, rej
end

local function fmt_row(r)
  return string.format("pill#%s{cov=%d/%d anger=%.2f hp=%d shots=%d need=%d}",
    tostring(r.id), r.cov or 0, r.npts or 0, r.anger or 0, r.hp or 0, r.shots or 0, r.need or 0)
end

local function start(state, world, info, cand, now, role, sub)
  local g = container(state)
  g._heat_role = role
  g._heat_sub  = sub
  g._heat_cap_why = nil
  local k, t = A()._heat_volley_start(state, world, info, g, cand, now, role)
  if state._heat_active then state._heat_active.ds = true end
  return k, t
end

-- ── Steering hook (steering.M.steer, before steer_core) ──────────────────
-- Returns keys, taps while a volley runs; nil lets the goal steer.
function M.steer(state, world, info, goal, now, los_fn)
  if not (C.DEFEND_DEAD_SUPPORT or C.DEFEND_SWEEP_HEAT) or not los_fn then return nil end
  if C.DEFEND_DEAD_SUPPORT then M.track(state, world, info, now) end
  local g = state._ds_g

  -- A volley is running.
  if g and g._heat_pid then
    local pid, role = g._heat_pid, g._heat_role
    if excluded(goal) or info.inboat then
      print2(string.format("%s t=%d pill#%s volley abort (goal=%s%s)",
        role == "sweep" and "SWEEP_HEAT" or "DEFEND_DEAD_SUPPORT", now, tostring(pid),
        tostring(goal and goal.kind), info.inboat and " inboat" or ""))
      A()._dh_abort(state, g, now)
      return nil
    end
    local shots, need = g._heat_shots or 0, g._heat_need or 0
    local k, t, done, hits, fired = A()._heat_volley_continue(state, world, info, g, now, los_fn)
    if k then return k, t end
    if role == "support" then
      local e = state._ds_sup and state._ds_sup[pid]
      if e and (hits or 0) > 0 then
        e.heated = now
        local sp = world.pills[pid]
        state._ds_repair = { pid = pid, mx = e.mx, my = e.my, tick = now }
        print2(string.format("DEFEND_DEAD_SUPPORT t=%d heat pill#%s done why=%s hits{%s/%d} fired{%s} anger=%.2f hp=%s -> repair",
          now, tostring(pid), tostring(done), tostring(hits), shots, tostring(fired),
          sp and sp.anger or 0, sp and tostring(sp.health) or "-"))
      else
        print2(string.format("DEFEND_DEAD_SUPPORT t=%d heat pill#%s ended why=%s hits{%s/%d} -> retry later",
          now, tostring(pid), tostring(done), tostring(hits), shots))
      end
    elseif role == "sweep" then
      local s = state._ds_sweep
      local capped = shots < need
      if s then s.second_ok = capped and (s.n or 0) < 2 end
      print2(string.format("SWEEP_HEAT t=%d end pill#%s why=%s hits{%s/%d} need{%d} fired{%s} -> %s",
        now, tostring(pid), tostring(done), tostring(hits), shots, need, tostring(fired),
        capped and "capped: a second pill may heat" or "done"))
    end
    g._heat_role, g._heat_sub = nil, nil
    return nil
  end
  if state._heat_active then return nil end   -- another volley owns the gun
  if excluded(goal) or info.inboat then return nil end

  -- Sweep heat first: the sweeper is on its way in.
  if C.DEFEND_SWEEP_HEAT then
    local sw = M.sweep_detect(state, world)
    if sw then
      local key = string.format("%s|%s", tostring(sw.dead_id), tostring(sw.E.id))
      local s = state._ds_sweep
      if not s or s.key ~= key
         or (now - (s.tick or -1e9)) > (C.ATTACK_TANK_HEAT_RETRY_TICKS or 150) then
        s = { key = key, tick = now, n = 0, done = {}, second_ok = true }
        state._ds_sweep = s
      end
      if (s.n or 0) == 0 or s.second_ok then
        local ok, rej = M.sweep_pick(state, world, info, sw, now, los_fn, s.done)
        local head = string.format("SWEEP_HEAT t=%d dead=pill#%s@(%d,%d) enemy=#%s speed=%.1f d=%.1ft along=%.0f perp=%.0f/%.0f",
          now, tostring(sw.dead_id), sw.dp.mx, sw.dp.my, tostring(sw.E.id), sw.speed,
          sw.d_now / 256.0, sw.along, sw.perp, sw.tol)
        if #ok == 0 then
          local parts = {}
          local rids = {}
          for id in pairs(rej) do rids[#rids + 1] = id end
          table.sort(rids)
          for _, id in ipairs(rids) do parts[#parts + 1] = string.format("#%s:%s", tostring(id), rej[id]) end
          local why = (#parts == 0) and "no_friendly_pill" or table.concat(parts, " ")
          local lk = key .. "|" .. why
          if s.none_log ~= lk then
            s.none_log = lk
            print2(head .. " -> none (" .. why .. ")")
          end
        else
          local best = ok[1]
          local others = {}
          for i = 2, math.min(#ok, 4) do others[#others + 1] = fmt_row(ok[i]) end
          print2(string.format("%s -> heat %s%s%s", head, fmt_row(best),
            (s.n or 0) > 0 and " (second pill: first was capped)" or "",
            #others > 0 and (" | next " .. table.concat(others, " ")) or ""))
          s.n = (s.n or 0) + 1
          s.done[best.id] = true
          s.second_ok = false
          s.tick = now
          return start(state, world, info, best, now, "sweep", "sweep_heat")
        end
      end
    end
  end

  -- Support heat during the dead-pill defend.
  if C.DEFEND_DEAD_SUPPORT and goal and goal.kind == "defend_pill" and goal.dead_pill then
    local cand, why, pid = M.support_cand(state, world, info, now, los_fn)
    if cand then
      state._ds_sup_log = nil
      print2(string.format("DEFEND_DEAD_SUPPORT t=%d heat pill#%s shots{%d} = min(cap %d, need %d, hp_cap %d hp=%d) anger=%.2f gun=%.1f",
        now, tostring(cand.id), cand.shots, C.DEFEND_DEAD_SUPPORT_HEAT_SHOTS or 4,
        cand.need, cand.allowed, cand.hp, cand.anger, cand.d_wu / 256.0))
      return start(state, world, info, cand, now, "support", "dead_support_heat")
    elseif pid then
      local lk = tostring(pid) .. "|" .. tostring(why)
      if state._ds_sup_log ~= lk then
        state._ds_sup_log = lk
        print2(string.format("DEFEND_DEAD_SUPPORT t=%d heat pill#%s wait (%s)", now, tostring(pid), tostring(why)))
      end
    end
  end
  return nil
end

return M
