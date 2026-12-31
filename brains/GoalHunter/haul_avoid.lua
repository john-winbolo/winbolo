-- =========================================================================
-- haul_avoid.lua -- C.HAUL_AVOID_COVER (Andrew, 2026-12-05)
--
-- "The whole point of haul is to be cautious when two conditions are met:
-- 1) no builder, 2) holding pills in tank." and "it should stay in its damn
-- influence territory".
--
-- While the haul level is 1.0 for the no-builder reason (M.no_builder: carry
-- >= 1 and our builder DEAD or MOVING, the rule goals.lua haul_flee_eval
-- uses), a candidate goal is REJECTED when its target square, or any square
-- of its route, is
--   * in the fire of a live hostile or neutral pill (health > 0, not in a
--     tank): Euclidean tile-centre distance <= PILL_FIRE_RANGE (the
--     threat.coverage_at disk) with a clear shell line
--     (pathfinder.wall_hp_between == 0, as count_new_exposure_pills), or
--   * outside our influence territory: cpf.influence_at < 0 (the test
--     pt2_dbl.lua cross_bar uses). Influence 0 (unclaimed) is outside too,
--     but it is rejected only when it is also in pill fire, so in practice
--     0 passes unless a pill covers it.
-- Route = the Dijkstra slate trace (cpf.dijkstra_trace_path_by_kind, the
-- path the drive follows), trimmed to the squares after our own square.
-- When no slate reached the target, the straight segment tank -> target,
-- one square per step.
--
-- Exempt kinds (their job is to protect or escape, or they have their own
-- haul rules): M.EXEMPT below. attack_pill is exempt as a whole: the pill
-- take keeps its own haul rules (PT2_HAUL_KEEP_TAKE, CARRY_APPROACH_*).
--
-- Flee: M.flee_pick re-chooses the flee_to_base target among the friendly
-- bases by route score = route squares on enemy ground (influence < 0) +
-- distinct pills whose fire covers a route square. Tie -> lower path cost.
-- The current flee base is kept unless another base is strictly better.
-- C.HAUL_FLEE_NEAR_BASE changes three things (M.flee_pick):
--   * a pill that already fires on our own square counts on a route square
--     only when that square is nearer to it than we are (every route leaves
--     its fire; a route that moves away is no worse);
--   * equal route score: the lower cost wins (cost + ALLY_CLAIMED_REFUEL_
--     PENALTY per ally on the pad or claiming it, M.flee_ally_n); the current
--     base is kept only within REFUEL_BASE_STICK_MARGIN (goals.refuel_stick);
--   * so each replan re-checks the pick with the costs of now.
-- C.HAUL_FLEE_REFUEL_STICKY: with the builder out on a job (alive), the
-- refuel_at_base base is kept, and the flee goal that came from it keeps it.
--
-- Explore: M.explore_guard checks the explore goal the same way. A rejected
-- target gives way to the cheapest frontier square that passes. When no
-- frontier square passes, the tank holds (goto_tile) on the friendly base
-- M.flee_pick names: the lowest route score.
--
-- Logs: HAUL_AVOID_COVER (edge-triggered per row), HAUL_FLEE_BASE,
-- HAUL_HOLD_BASE.
-- Kept in its own module: goals.lua's main chunk is at the 200-local limit.
-- =========================================================================
local C      = require("constants")
local cpf    = require("cpathfinder")
local PF     = require("pathfinder")
local print2 = require("print2")
local U      = require("util")
local ally_state = require("ally_state")
local bit    = require("bit")

local M = {}

-- Goal kinds never rejected here.
M.EXEMPT = {
  refuel_at_base = true, flee_to_base = true, take_cover = true,
  place_pill_strategic = true, rescue_lgm = true,
  defend_pill = true,     -- protecting our own pill
  kill_lgm = true,        -- protecting: the enemy builder is close (HAUL_KEEP_LGM_KILL)
  wait_for_lgm = true, kill_me_wait = true,
  attack_pill = true,     -- pill take: own haul rules
  goto_tile = true,       -- a human's order
  flee_pill = true, escape_water = true,
}

-- cost_cache pools whose rows the per-candidate pass tags (the pools
-- rederive_pool_partial_best re-picks from), with their goal kind.
M.CACHE_POOLS = { [3] = "capture_base", [4] = "capture_pill",
                  [5] = "repair_pill", [7] = "attack_base" }

-- The cap of cpf.dijkstra_trace_path_by_kind (braincore.c): the whole route.
M.TRACE_MAX = 2048

-- The level 1.0 no-builder rule, shared with goals.lua haul_flee_eval.
function M.no_builder(info)
  local man = info.man_status
  return (info.carried_pills or 0) >= 1 and (man == C.LGM_DEAD or man == C.LGM_MOVING)
end

-- Is the rule in play this tick?
function M.on(info)
  return (C.HAUL_AVOID_COVER and M.no_builder(info)) or false
end

-- Live hostile/neutral pills on the ground, sorted by id (pairs order must
-- not decide which pill a log line names).
function M.fire_pills(world)
  local t = {}
  for id, p in pairs(world and world.pills or {}) do
    if (p.owner == "hostile" or p.owner == "neutral") and (p.health or 0) > 0
       and not p.in_tank and p.mx and p.my then
      t[#t + 1] = { id = id, mx = p.mx, my = p.my }
    end
  end
  table.sort(t, function(a, b) return a.id < b.id end)
  return t
end

-- Does pill p fire on square (mx,my)?
local function fires_on(p, mx, my, fr2)
  local dx, dy = p.mx - mx, p.my - my
  return dx * dx + dy * dy <= fr2 and PF.wall_hp_between(p.mx, p.my, mx, my) == 0
end
M.fires_on = fires_on   -- C.REFUEL_FIRE_FALLBACK route test (refuel_fire_fallback.lua)

-- Why square (mx,my) is outside the haul's safe ground, or nil.
function M.tile_why(pills, mx, my)
  local fr = C.PILL_FIRE_RANGE or 8
  local fr2 = fr * fr
  local inf = cpf.influence_at(mx, my) or 0
  for i = 1, #pills do
    if fires_on(pills[i], mx, my, fr2) then
      return string.format("pill_fire#%s inf=%.0f", tostring(pills[i].id), inf)
    end
  end
  if inf < 0 then return string.format("enemy_ground inf=%.0f", inf) end
  return nil
end

-- Route squares from (tmx,tmy) to (dmx,dmy), our own square left out.
-- Returns a flat {x1,y1,x2,y2,...} list and "path" or "line".
function M.route(tmx, tmy, dmx, dmy)
  local path = cpf.dijkstra_trace_path_by_kind(cpf.KIND_NORMAL, dmx, dmy, M.TRACE_MAX)
  if path and #path >= 2 then
    -- The slate's source may be behind us: start after our own square.
    local n = math.floor(#path / 2)
    local start = 2
    for i = 1, n do
      if path[2 * i - 1] == tmx and path[2 * i] == tmy then start = i + 1; break end
    end
    local out = {}
    for i = start, n do
      out[#out + 1] = path[2 * i - 1]; out[#out + 1] = path[2 * i]
    end
    return out, "path"
  end
  local out = {}
  local dx, dy = dmx - tmx, dmy - tmy
  local n = math.max(math.abs(dx), math.abs(dy))
  for i = 1, n do
    out[#out + 1] = tmx + math.floor(dx * i / n + 0.5)
    out[#out + 1] = tmy + math.floor(dy * i / n + 0.5)
  end
  return out, "line"
end

-- Per-tick memo (a goal is asked about by the cache pass, the pool pass and
-- the carry-forward guard on the same tick).
local function memo(state, info)
  local now = state.tick or 0
  local m = state._ha_memo
  local tx, ty = math.floor((info.tankx or 0) / 256), math.floor((info.tanky or 0) / 256)
  if not m or m.tick ~= now or m.tmx ~= tx or m.tmy ~= ty then
    m = { tick = now, tmx = tx, tmy = ty, why = {} }
    state._ha_memo = m
  end
  return m
end

-- Why goal g is rejected under the rule, or nil (rule off, exempt kind, or
-- safe). The text is the "why" fragment for logs and the pool panel.
function M.goal_why(state, world, info, g)
  if not (g and g.mx and g.my and M.on(info)) then return nil end
  if M.EXEMPT[g.kind] or g.km_ally_pn then return nil end
  local m = memo(state, info)
  local key = g.mx * 256 + g.my
  local hit = m.why[key]
  if hit ~= nil then return hit or nil end
  m.pills = m.pills or M.fire_pills(world)
  local why = M.tile_why(m.pills, g.mx, g.my)
  if why then
    why = "target " .. why
  else
    local r, src = M.route(m.tmx, m.tmy, g.mx, g.my)
    for i = 1, #r - 2, 2 do   -- the last square is the target, done above
      local w = M.tile_why(m.pills, r[i], r[i + 1])
      if w then
        why = string.format("route(%s) (%d,%d) %s", src, r[i], r[i + 1], w)
        break
      end
    end
  end
  m.why[key] = why or false
  return why
end

-- Edge-triggered HAUL_AVOID_COVER line per row (kind + target id).
function M.log(state, g, why, pool_idx)
  local lg = state._ha_logged
  if not lg then lg = {}; state._ha_logged = lg end
  local k = tostring(g.kind) .. "#" .. tostring(g.target_id)
  if lg[k] == why then return end
  lg[k] = why
  print2(string.format("HAUL_AVOID_COVER t=%d kind=%s id=%s pool=%s at=(%d,%d) why=%s",
    state.tick or 0, tostring(g.kind), tostring(g.target_id), tostring(pool_idx),
    g.mx or -1, g.my or -1, why))
end

-- Per-candidate pass over state.cost_cache (goals.lua finalize_pools, before
-- rederive_pool_partial_best), so a pool whose nearest row is rejected can
-- still offer a safe one. Clears its own tag the moment the rule stops
-- applying to a row.
function M.cache_pass(state, world, info)
  local cache = state.cost_cache
  if not cache then return end
  local on = M.on(info) and not state._order_reject
  if not on and not state._ha_tagged then return end
  local tagged = false
  for _, e in pairs(cache) do
    if type(e) == "table" and M.CACHE_POOLS[e._p] and e._mx and e._my then
      local why = nil
      if on and (e._reject == nil or e._reject == "haul_avoid_cover") then
        why = M.goal_why(state, world, info,
          { kind = M.CACHE_POOLS[e._p], mx = e._mx, my = e._my, target_id = e._id })
      end
      if why then
        if e._reject ~= "haul_avoid_cover" or e._haul_why ~= why then e.formula = nil end
        e._reject = "haul_avoid_cover"
        e._reject_remaining = 0
        e._haul_why = why
        tagged = true
        M.log(state, { kind = M.CACHE_POOLS[e._p], mx = e._mx, my = e._my,
                       target_id = e._id }, why, e._p)
      elseif e._reject == "haul_avoid_cover" then
        e._reject = nil
        e._reject_remaining = 0
        e._haul_why = nil
        e.formula = nil
      end
    end
  end
  state._ha_tagged = tagged
  if not on then state._ha_logged = nil end
end

-- Pool pass (goals.lua goal_selection, beside the STAY_AREA pass): every
-- assembled pool row, whatever pool it came from, at the reject sentinel.
function M.pool_pass(state, world, info, pool)
  if not M.on(info) or state._order_reject then return end
  for _, c in ipairs(pool) do
    local g = c.goal
    local why = g and M.goal_why(state, world, info, g)
    if why then
      c.cost = C.POOL_REJECT_COST or 1e30
      c._haul_avoid = why
      c.desc = (c.desc or "") .. " REJECT haul_avoid_cover{" .. why .. "}"
      M.log(state, g, why, c._pool_idx)
    end
  end
end

-- Route score of one base: squares on enemy ground + distinct covering pills.
-- here (C.HAUL_FLEE_NEAR_BASE, M.pills_here): pill id -> squared distance
-- from our own square, for the pills that fire on it now. Such a pill counts
-- only on a route square nearer to it than we are.
function M.route_score(pills, tmx, tmy, mx, my, here)
  local fr = C.PILL_FIRE_RANGE or 8
  local fr2 = fr * fr
  local r = M.route(tmx, tmy, mx, my)
  if #r == 0 then r = { mx, my } end   -- standing on it: the base square counts
  local enemy, seen, np = 0, {}, 0
  for i = 1, #r, 2 do
    local x, y = r[i], r[i + 1]
    if (cpf.influence_at(x, y) or 0) < 0 then enemy = enemy + 1 end
    for j = 1, #pills do
      local p = pills[j]
      if not seen[p.id] and fires_on(p, x, y, fr2) then
        local d0 = here and here[p.id]
        local dx, dy = p.mx - x, p.my - y
        if not d0 or dx * dx + dy * dy < d0 then
          seen[p.id] = true; np = np + 1
        end
      end
    end
  end
  return enemy + np, enemy, np
end

-- C.HAUL_FLEE_NEAR_BASE: the pills that fire on our own square now, as
-- id -> squared distance (route_score's here), and their ids for the log.
function M.pills_here(pills, tmx, tmy)
  local fr = C.PILL_FIRE_RANGE or 8
  local fr2 = fr * fr
  local here, ids = {}, {}
  for j = 1, #pills do
    local p = pills[j]
    if fires_on(p, tmx, tmy, fr2) then
      local dx, dy = p.mx - tmx, p.my - tmy
      here[p.id] = dx * dx + dy * dy
      ids[#ids + 1] = tostring(p.id)
    end
  end
  return here, ids
end

-- C.HAUL_FLEE_NEAR_BASE: how many allies hold base id (b) against us.
--   * on the pad now: an ally tank in our view on the base square
--     (info.objects, as init.lua's wait_for_ally check);
--   * claiming it: an ally (not dead since its last slate) whose slate goal
--     is refuel_at_base or flee_to_base on this base, when the pool-1 refuel
--     claim rule (goals.lua) makes us the one who pays: the needy one (below
--     ARMOUR_COMBAT or SHELLS_COMBAT) keeps it, else the lower player number.
-- Returns the count and the ally player numbers for the log.
function M.flee_ally_n(state, info, id, b)
  local n, who, seen = 0, {}, {}
  for _, ob in ipairs(info.objects or {}) do
    if ob.type == 0 and bit.band(ob.info or 0, 1) == 0
       and bit.rshift(ob.x or 0, 8) == b.mx and bit.rshift(ob.y or 0, 8) == b.my
       and ob.idnum ~= info.player_number and not seen[ob.idnum or -1] then
      seen[ob.idnum or -1] = true
      n = n + 1; who[#who + 1] = "p" .. tostring(ob.idnum) .. "on"
    end
  end
  local now = state.tick or 0
  local our_low = (info.armour or 0) < (C.ARMOUR_COMBAT or 30)
               or (info.shells or 0) < (C.SHELLS_COMBAT or 30)
  for pn, slot in ally_state.iter_active(now, 1750) do
    if pn ~= info.player_number and not seen[pn]
       and not (state.tank_dead_at and state.tank_dead_at[pn]
                and state.tank_dead_at[pn] > (slot.last_tick or 0)) then
      local h = slot.info
      if h and (h.goal == "refuel_at_base" or h.goal == "flee_to_base")
         and tonumber(h.target) == id then
        local ally_low = (h.low == "1")
        local we_pay
        if ally_low ~= our_low then we_pay = ally_low
        else we_pay = pn < (info.player_number or 99) end
        if we_pay then
          seen[pn] = true
          n = n + 1; who[#who + 1] = "p" .. tostring(pn) .. h.goal:sub(1, 1)
        end
      end
    end
  end
  return n, who
end

-- Re-choose the flee base (goals.lua critical-flee injection, haul level > 0).
-- base/bid/bdist: nearest_resupply_base's pick; cands: its candidate list.
-- cur_mx/cur_my: the base we already flee to, if any. Returns base, id, cost.
function M.flee_pick(state, world, info, tmx, tmy, boat, base, bid, bdist, cands, cur_mx, cur_my)
  state._ha_flee_sticky = nil
  local bases = world and world.bases or {}
  local list, seen = {}, {}
  for _, c in ipairs(cands or {}) do
    if c.id ~= nil then
      seen[c.id] = true
      local b = bases[c.id]
      if b and not c.reject and (c.score or -1) >= 0
         and (b.owner == "friendly" or c.id == bid) then
        -- tw: C.REFUEL_TRAVEL_WEIGHT extra (rank - score from
        -- nearest_resupply_base); 0 when the knob is off.
        list[#list + 1] = { id = c.id, b = b, cost = (c.id == bid) and bdist or c.score,
                            travel = c.travel, tw = (c.rank and c.score) and (c.rank - c.score) or 0 }
      end
    end
  end
  -- Friendly bases nearest_resupply_base's Manhattan early exit never priced.
  for id, b in pairs(bases) do
    if not seen[id] and b.owner == "friendly" then
      local t = cpf.smart_cost(cpf.KIND_NORMAL, tmx, tmy, b.mx, b.my, boat and 1 or 0,
                               info.shells or 32, info.trees or 0, info.mines or 0, info.armour or 40)
      if t and t < 1e29 then
        local tw = 0
        local G = require("goals")
        local w = G.refuel_tw(info)
        if w then
          local tv = G.refuel_travel_part(tmx, tmy, b.mx, b.my, boat and 1 or 0, info, t)
          if type(tv) == "number" and tv < 1e29 then tw = (w - 1) * tv end
        end
        list[#list + 1] = { id = id, b = b, cost = t, travel = t, tw = tw }
      end
    end
  end
  if #list == 0 then return base, bid, bdist end
  local pills = M.fire_pills(world)
  -- C.HAUL_FLEE_NEAR_BASE: pills on our own square; ally claims in the cost.
  local near = C.HAUL_FLEE_NEAR_BASE and true or false
  local here, here_ids = nil, nil
  if near then here, here_ids = M.pills_here(pills, tmx, tmy) end
  local pen = C.ALLY_CLAIMED_REFUEL_PENALTY or 100
  local best, orig, cur
  for _, e in ipairs(list) do
    e.score, e.enemy, e.np = M.route_score(pills, tmx, tmy, e.b.mx, e.b.my, here)
    -- C.REFUEL_TRAVEL_WEIGHT: the cost tie-break ranks on cost + the extra
    -- travel weight; the returned cost stays unweighted.
    e.rank = e.cost + (e.tw or 0)
    if near then
      e.ally, e.ally_who = M.flee_ally_n(state, info, e.id, e.b)
      e.rank = e.cost + (e.tw or 0) + e.ally * pen
    end
    if not best or e.score < best.score
       or (e.score == best.score and (e.rank < best.rank
           or (e.rank == best.rank and e.id < best.id))) then
      best = e
    end
    if e.id == bid then orig = e end
    if cur_mx and e.b.mx == cur_mx and e.b.my == cur_my then cur = e end
  end
  local kept = false
  if near then
    -- Equal route score: keep the current base only within the refuel
    -- scorer's own stick margin (C.REFUEL_BASE_STICK_MARGIN).
    if cur and best ~= cur and best.score == cur.score
       and require("goals").refuel_stick(state, "haul_flee", cur.id, cur.rank, best.id, best.rank) then
      best = cur; kept = true
    end
  elseif cur and best ~= cur and best.score >= cur.score then best = cur; kept = true end
  -- C.REFUEL_CARRY_SAFE_BASE (goals.lua M.refuel_carry_choose): on the flee
  -- path (base given), carrying pills, the rule may replace this pick, in
  -- this function's order (route score, then cost). The sticky keep below
  -- still wins.
  local carry_note = ""
  if base ~= nil then
    local G = require("goals")
    if G.refuel_carry_safe_on(info) then
      for _, e in ipairs(list) do e.pad_safe = G.refuel_pad_safe(world, e.b.mx, e.b.my) end
      local e, chip = G.refuel_carry_choose(state, info, list, best, function(x, y)
        return x.score < y.score or (x.score == y.score and (x.rank < y.rank
               or (x.rank == y.rank and x.id < y.id)))
      end)
      if e then best, kept, carry_note = e, false, chip end
    end
  end
  -- C.HAUL_FLEE_REFUEL_STICKY: the builder is out on a job (alive). Keep the
  -- base the refuel_at_base goal drives to, and keep it while the flee goal
  -- that came from it holds (goal._ha_sticky, set by the goals.lua flee
  -- injection from state._ha_flee_sticky).
  local g = state.goal
  if C.HAUL_FLEE_REFUEL_STICKY and cur and info.man_status == C.LGM_MOVING and g
     and (g.kind == "refuel_at_base" or (g.kind == "flee_to_base" and g._ha_sticky)) then
    if best ~= cur then kept = true end
    best = cur
    state._ha_flee_sticky = true
  end
  state._ha_flee_note = string.format(" haul_flee{#%s route=%d enemy=%d pills=%d%s}",
    tostring(best.id), best.score, best.enemy, best.np,
    state._ha_flee_sticky and " sticky" or (kept and " kept" or "")) .. carry_note
  local key = tostring(best.id) .. "|" .. tostring(bid) .. (state._ha_flee_sticky and "|s" or "")
  if key ~= state._ha_flee_key then
    state._ha_flee_key = key
    print2(string.format("HAUL_FLEE_BASE t=%d pick=#%s@(%d,%d) route=%d enemy=%d pills=%d cost=%.0f"
      .. " cheapest=#%s@(%d,%d) route=%s cost=%.0f kept=%s n=%d",
      state.tick or 0, tostring(best.id), best.b.mx, best.b.my, best.score, best.enemy, best.np,
      best.cost or 0, tostring(bid), base and base.mx or -1, base and base.my or -1,
      orig and tostring(orig.score) or "-", bdist or 0,
      state._ha_flee_sticky and "sticky" or tostring(kept), #list))
    -- C.HAUL_FLEE_NEAR_BASE: every base it weighed, on the same change.
    if near then
      local parts = {}
      for _, e in ipairs(list) do
        parts[#parts + 1] = string.format("#%s route=%d cost=%.0f ally=%d%s",
          tostring(e.id), e.score, e.cost or 0, e.ally or 0,
          (e.ally or 0) > 0 and ("(" .. table.concat(e.ally_who, ",") .. ")") or "")
      end
      table.sort(parts)
      print2(string.format("HAUL_FLEE_NEAR t=%d pick=#%s here_pills=%s cur=#%s bases=[%s]",
        state.tick or 0, tostring(best.id), #here_ids > 0 and table.concat(here_ids, ",") or "-",
        cur and tostring(cur.id) or "-", table.concat(parts, "; ")))
    end
  end
  return best.b, best.id, best.cost
end

-- The explore goal under the rule (goals.lua M.pick_goal). Returns g when it
-- passes (or the rule is off); else the cheapest frontier square that passes,
-- in the frontier heap's own cost order (the order exploration.best_frontier
-- pops, with the same visited / MIN_EXPLORE_DIST / STAY_AREA filters); else a
-- hold on the friendly base with the lowest flee route score; else "none"
-- (no friendly base: stand still rather than cross).
function M.explore_guard(state, world, info, g, quiet)
  if not (g and g.kind == "explore" and g.mx and g.my and M.on(info)) then return g end
  local why = M.goal_why(state, world, info, g)
  if not why then return g end
  if not quiet then
    M.log(state, { kind = "explore", target_id = g.mx .. "," .. g.my, mx = g.mx, my = g.my },
          why, nil)
  end
  local tmx, tmy = math.floor(info.tankx / 256), math.floor(info.tanky / 256)
  local h, keys = state.frontier, {}
  for i = 1, (h and h.n) or 0 do
    if h[i] then keys[#keys + 1] = h[i] end
  end
  table.sort(keys)
  local visited = state.visited or {}
  for _, v in ipairs(keys) do
    local fx, fy = v % 256, math.floor(v / 256) % 256
    if (fx ~= g.mx or fy ~= g.my) and not visited[U.mkey(fx, fy)]
       and U.rdist(tmx, tmy, fx, fy) >= C.MIN_EXPLORE_DIST and U.stay_in(fx, fy)
       and not M.goal_why(state, world, info, { kind = "explore", mx = fx, my = fy }) then
      state._ha_hold_key = nil
      return { kind = "explore", mx = fx, my = fy, wx = U.m2w(fx), wy = U.m2w(fy),
               _haul_explore = true }
    end
  end
  local cur = state.goal
  local cmx, cmy
  if cur and cur._haul_hold then cmx, cmy = cur.mx, cur.my end
  local b, bid = M.flee_pick(state, world, info, tmx, tmy, info.inboat, nil, nil, nil, nil, cmx, cmy)
  local key = b and (tostring(bid) .. "@" .. b.mx .. "," .. b.my) or "none"
  if key ~= state._ha_hold_key then
    state._ha_hold_key = key
    print2(string.format("HAUL_HOLD_BASE t=%d explore=(%d,%d) frontier=%d hold=%s",
      state.tick or 0, g.mx, g.my, #keys, b and ("#" .. tostring(bid)
        .. string.format("@(%d,%d)", b.mx, b.my)) or "none (no friendly base)"))
  end
  if not b then return { kind = "none", mx = 0, my = 0, wx = 0, wy = 0, _haul_hold = true } end
  return { kind = "goto_tile", mx = b.mx, my = b.my, wx = U.m2w(b.mx), wy = U.m2w(b.my),
           target_id = bid, _haul_hold = true }
end

-- =========================================================================
-- Stuck trackers: C.KILL_LGM_STUCK and C.HAUL_STUCK_UNDER_FIRE (constants.lua).
-- Debug session 20261205_213607_4_shakedown_bcb bot1 t=85498..85640.
-- =========================================================================
-- The tank must move this far (world units, Chebyshev) from its anchor to
-- count as moving: steering.lua STUCK_MOVE_WU.
M.STILL_MOVE_WU = 24

-- Shared still / fire tracker, updated every think (init.lua, beside the
-- _last_damage_tick stamp). state._ha_still = { ax, ay = anchor, since =
-- tick the anchor was set, shells = last shell count, fire = tick shells
-- last went down }.
function M.track(state, info, now)
  local x, y = info.tankx or 0, info.tanky or 0
  local sh = info.shells or 0
  local st = state._ha_still
  if not st then
    state._ha_still = { ax = x, ay = y, since = now, shells = sh, fire = -1e9 }
    return
  end
  if math.max(math.abs(x - st.ax), math.abs(y - st.ay)) > M.STILL_MOVE_WU then
    st.ax, st.ay, st.since = x, y, now
  end
  if sh < st.shells then st.fire = now end
  st.shells = sh
end

-- Ages for the log lines and tests: still ticks, ticks since a shell went
-- out, ticks since damage (huge when none).
function M.ages(state, now)
  local st = state._ha_still
  local still = st and (now - st.since) or 0
  local fire_age = st and (now - st.fire) or 1e9
  local dmg_age = state._last_damage_tick and (now - state._last_damage_tick) or 1e9
  return still, fire_age, dmg_age
end

-- C.HAUL_STUCK_UNDER_FIRE: pills aboard, damage within W, still for W and no
-- shell out for W (W = C.STUCK_UNDER_FIRE_TICKS). Read by goals.lua
-- haul_flee_eval (level 1.0, triggered).
function M.stuck_fire(state, info, now)
  if not C.HAUL_STUCK_UNDER_FIRE then return false end
  if (info.carried_pills or 0) < 1 then return false end
  local w = C.STUCK_UNDER_FIRE_TICKS or 40
  local still, fire_age, dmg_age = M.ages(state, now or state.tick or 0)
  return dmg_age <= w and still >= w and fire_age >= w
end

-- Drop kill_lgm: block its builder, force a replan, take pool 13 out now.
local function kill_lgm_drop(state, g, now, why)
  local tid = g.target_id
  if tid == nil then tid = (g.mx or 0) * 256 + (g.my or 0) end
  state._kill_lgm_bl = state._kill_lgm_bl or {}
  state._kill_lgm_bl[tid] = now + (C.KILL_LGM_STUCK_BLOCK_TICKS or 300)
  state._force_replan_reason = state._force_replan_reason or why
  if state.pool_cache then state.pool_cache[13] = nil end
  state._kls = nil
  return tid
end

-- C.KILL_LGM_STUCK: progress check for the kill_lgm goal. state._kls =
-- { tid, start, best_d, dprog }. Progress = the tank moved (track's anchor),
-- a shell went out, or the builder got STILL_MOVE_WU closer than his best.
-- Returns true when it dropped the goal.
function M.kill_lgm_check(state, info, now)
  local g = state.goal
  if not (C.KILL_LGM_STUCK and g and g.kind == "kill_lgm") then
    state._kls = nil
    return false
  end
  local k = state._kls
  if not k or k.tid ~= g.target_id then
    k = { tid = g.target_id, start = now, dprog = now }
    state._kls = k
  end
  for _, e in ipairs((state.perc and state.perc.enemy_lgms) or {}) do
    if (g.target_id ~= nil and e.idnum == g.target_id)
       or (g.target_id == nil and e.mx == g.mx and e.my == g.my) then
      if e.wx and e.wy then
        local dx, dy = e.wx - (info.tankx or 0), e.wy - (info.tanky or 0)
        local d = math.sqrt(dx * dx + dy * dy)
        if not k.best_d then
          k.best_d = d
        elseif d < k.best_d - M.STILL_MOVE_WU then
          k.best_d, k.dprog = d, now
        end
      end
      break
    end
  end
  local still, fire_age, dmg_age = M.ages(state, now)
  local wf = C.STUCK_UNDER_FIRE_TICKS or 40
  local w = (dmg_age <= wf) and wf or (C.KILL_LGM_STUCK_TICKS or 100)
  local last = math.max(k.start, now - still, now - fire_age, k.dprog)
  if now - last < w then return false end
  local tid = kill_lgm_drop(state, g, now, "kill_lgm_stuck")
  print2(string.format("KILL_LGM_STUCK t=%d still_ticks=%d last_fire_age=%s dmg_age=%s target=%s"
    .. " at=(%d,%d) window=%d carry=%d armour=%d block=%d",
    now, still, fire_age >= 1e8 and "-" or tostring(fire_age),
    dmg_age >= 1e8 and "-" or tostring(dmg_age), tostring(tid),
    math.floor((info.tankx or 0) / 256), math.floor((info.tanky or 0) / 256), w,
    info.carried_pills or 0, info.armour or 0, C.KILL_LGM_STUCK_BLOCK_TICKS or 300))
  return true
end

-- Every think (init.lua): the tracker, then HAUL_STUCK_FIRE (edge, and again
-- every STUCK_UNDER_FIRE_TICKS while it holds: forced replan; a kill_lgm goal
-- is dropped), then the kill_lgm progress check.
function M.tick(state, info, now)
  M.track(state, info, now)
  if M.stuck_fire(state, info, now) then
    local w = C.STUCK_UNDER_FIRE_TICKS or 40
    if not state._ha_stuck_t or now - state._ha_stuck_t >= w then
      state._ha_stuck_t = now
      local g = state.goal
      local still, fire_age, dmg_age = M.ages(state, now)
      print2(string.format("HAUL_STUCK_FIRE t=%d carry=%d dmg_age=%d still_ticks=%d last_fire_age=%s goal=%s"
        .. " at=(%d,%d) armour=%d",
        now, info.carried_pills or 0, dmg_age, still,
        fire_age >= 1e8 and "-" or tostring(fire_age), tostring(g and g.kind),
        math.floor((info.tankx or 0) / 256), math.floor((info.tanky or 0) / 256), info.armour or 0))
      state._force_replan_reason = state._force_replan_reason or "haul_stuck_fire"
      if g and g.kind == "kill_lgm" then
        local tid = kill_lgm_drop(state, g, now, "haul_stuck_fire")
        print2(string.format("KILL_LGM_STUCK t=%d still_ticks=%d last_fire_age=%s dmg_age=%d target=%s"
          .. " why=haul_stuck_fire block=%d",
          now, still, fire_age >= 1e8 and "-" or tostring(fire_age), dmg_age, tostring(tid),
          C.KILL_LGM_STUCK_BLOCK_TICKS or 300))
      end
    end
  else
    state._ha_stuck_t = nil
  end
  return M.kill_lgm_check(state, info, now)
end

return M
