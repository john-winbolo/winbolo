-- =========================================================================
-- farm_en_route.lua -- C.FARM_EN_ROUTE_ONLY (Andrew 2026-12-17).
--
-- A pill take that is short of trees for its shield walls does not stop in
-- gather_trees any more: the tank drives to its standoff (attack.lua
-- plan_position sets goal._fer_need) and builder.decide asks M.pick for a
-- tree the builder may farm on the way. A tree passes when:
--   (a) it is within LGM_DEPLOY_DIST_REFUEL of a square of the nav path;
--   (b) the nearest such square is ahead of the tank on that path;
--   (c) the trip (walk out, farm, walk back to the MOVING tank: the
--       TRIP_RACE_PROJECT_NAV projection) has him home before the tank
--       reaches the path's end (the standoff); with an enemy seen, the trip
--       race passes on the current nav plan (not the meet plan, not
--       refused);
--   (d) danger.lgm_path_safe_enhanced at LGM_GATHER_MAX_DANGER passes;
-- and lgm_can_reach and the send funnel (refuse) let him go.
-- The trees are tried nearest-ahead first, at most LGM_GATHER_RETRIES of
-- them a tick, and the trip race for one of them a tick. No tree passes: no farm (the walls are built only with the
-- trees on hand, at the standoff).
--
-- Log (edge-triggered per tree):
--   FARM_EN_ROUTE t=.. tree=(x,y) ahead=.. meet=.. -> ok|skip why=..
-- why = behind | off_path | strand | danger | none.
-- ahead = path squares from the tank to the tree's nearest path square
-- (<= 0: alongside or behind); meet = home tick / tank's arrival tick at
-- the path's end (brain ticks from now; "stuck" = never home).
-- =========================================================================

local bit = require("bitcompat")
local C   = require("constants")
local U   = require("util")
local BKO = require("builder_keepout")
local P   = BKO._race.proj
local print2 = require("print2")

local M = {}

-- The forests near the nav path: { mx, my, j, d } with j the index of the
-- nearest waypoint (ties: the lower index) and d that distance (U.rdist).
-- Cached on the chain table (a new nav = a new table); the squares are
-- re-read on use (a farmed tree is grass).
local function path_forests(chain, nwp, R)
  local seen, out = {}, {}
  for i = 1, nwp do
    local cx, cy = chain[2 * i - 1], chain[2 * i]
    for dy = -R, R do
      for dx = -R, R do
        local fx, fy = cx + dx, cy + dy
        if U.in_map(fx, fy) and U.ttype(fx, fy) == C.T_FOREST then
          local d = U.rdist(cx, cy, fx, fy)
          if d <= R then
            local k = fy * 256 + fx
            local e = seen[k]
            if not e then
              e = { mx = fx, my = fy, j = i, d = d }
              seen[k] = e
              out[#out + 1] = e
            elseif d < e.d then
              e.j, e.d = i, d
            end
          end
        end
      end
    end
  end
  return out
end

-- The nav path to the standoff: steering's chain when it runs to pf.dest,
-- else the Dijkstra trace to pf.dest (holding steering's next step), else
-- the last good trace to the same pf.dest. state.pf.path_chain can be a
-- stale 1-2 square A* trace (builder_pool.live_chain; farm_en_route_on:
-- {121,125, 122,125} while the Dijkstra drove to (132,126), so every tree
-- read "strand"). Returns a view { pf = { path_chain = .. } } for P.chain
-- and P.route (the trip race's send rule keeps state.pf as it is).
local function chain_view(state)
  local pf = state.pf
  if not pf then return nil end
  local dx, dy = pf.dest_mx, pf.dest_my
  local ch = pf.path_chain
  local n = ch and #ch or 0
  local function ends_at_dest(c)
    local k = #c
    return k >= 4 and c[k - 1] == dx and c[k] == dy
  end
  local chain
  if n >= 4 and ends_at_dest(ch) then
    chain = ch
  elseif dx and dx >= 0 and type(cpf_dijkstra_trace_path) == "function" then
    local nx, ny = pf.next_mx, pf.next_my
    local function holds_next(c)
      if not nx or nx < 0 then return true end
      for i = 1, #c - 1, 2 do
        if c[i] == nx and c[i + 1] == ny then return true end
      end
      return false
    end
    local tr = cpf_dijkstra_trace_path(0, dx, dy)   -- 0 = cpf.KIND_NORMAL
    local last = state._fer_trace
    if tr and ends_at_dest(tr) and holds_next(tr) then
      chain = tr
      state._fer_trace = { dx = dx, dy = dy, tr = tr }
    elseif last and last.dx == dx and last.dy == dy and holds_next(last.tr) then
      chain = last.tr
    end
  end
  if not chain then return nil end
  return { pf = { path_chain = chain, chain_goal_kind = pf.chain_goal_kind,
                  chain_goal_tid = pf.chain_goal_tid },
           goal = state.goal, tick = state.tick }
end

-- The tank's index on the chain: proj.chain's first square ahead, less one
-- (the square it stands on, or the last one it passed).
local function tank_index(first)
  return first - 1
end

-- One log line, printed when the tree's verdict changes (the pick and the
-- pool's rows keep their own edges; a new meet alone is not a new line).
local function log(b, now, mx, my, ahead, meet, verdict, site)
  local key = string.format("%s:%d,%d", site or "pick", mx or -1, my or -1)
  b._fer_log = b._fer_log or {}
  if b._fer_log[key] == verdict then return end
  b._fer_log[key] = verdict
  local body = string.format("ahead=%s meet=%s -> %s", tostring(ahead), meet or "-", verdict)
  if mx then
    print2(string.format("FARM_EN_ROUTE t=%d tree=(%d,%d) %s", now, mx, my, body))
  else
    print2(string.format("FARM_EN_ROUTE t=%d tree=- %s", now, body))
  end
end

-- The farm pick. b = state.builder (b.farm_en_route = { need }).
-- o = { can_reach(info, mx, my), safe(info, mx, my) (lgm_path_safe_enhanced
-- at LGM_GATHER_MAX_DANGER), refuse(site, mx, my) (the send funnel) }.
-- Returns { x, y, action = BUILDMODE_FARM, site = "farm_en_route" } or nil.
function M.pick(state, world, info, now, b, o)
  local R = C.LGM_DEPLOY_DIST_REFUEL or 5
  local tries = C.LGM_GATHER_RETRIES or 5
  local view = chain_view(state)
  local chain, first, nwp
  if view then chain, first, nwp = P.chain(view, info) end
  if not chain then
    log(b, now, nil, nil, "-", nil, "skip why=none (no nav path)")
    return nil
  end
  local cache = b._fer_cache
  if not (cache and cache.chain == chain and cache.nwp == nwp) then
    cache = { chain = chain, nwp = nwp, list = path_forests(chain, nwp, R) }
    b._fer_cache = cache
  end
  local ti = tank_index(first)
  local ahead_list, behind = {}, {}
  for _, e in ipairs(cache.list) do
    if U.ttype(e.mx, e.my) == C.T_FOREST and U.stay_in(e.mx, e.my) then
      if e.j > ti then ahead_list[#ahead_list + 1] = e else behind[#behind + 1] = e end
    end
  end
  -- The forests by the tank that the path does not pass (the old gather's
  -- search box): off_path, logged only.
  local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  local near = {}
  for dy = -R, R do
    for dx = -R, R do
      local fx, fy = tmx + dx, tmy + dy
      if U.in_map(fx, fy) and U.ttype(fx, fy) == C.T_FOREST
         and U.rdist(tmx, tmy, fx, fy) <= R then
        local on = false
        for _, e in ipairs(cache.list) do
          if e.mx == fx and e.my == fy then on = true; break end
        end
        if not on then near[#near + 1] = { mx = fx, my = fy, d = U.rdist(tmx, tmy, fx, fy) } end
      end
    end
  end
  table.sort(near, function(a, c) return a.d < c.d end)
  for k = 1, math.min(#near, tries) do
    log(b, now, near[k].mx, near[k].my, "-", nil, "skip why=off_path")
  end
  table.sort(behind, function(a, c)
    return U.rdist(tmx, tmy, a.mx, a.my) < U.rdist(tmx, tmy, c.mx, c.my)
  end)
  for k = 1, math.min(#behind, tries) do
    local e = behind[k]
    log(b, now, e.mx, e.my, e.j - ti, nil, "skip why=behind")
  end
  if #ahead_list == 0 then
    log(b, now, nil, nil, "-", nil, "skip why=none")
    return nil
  end
  table.sort(ahead_list, function(a, c)
    if a.j ~= c.j then return a.j < c.j end
    return a.d < c.d
  end)
  local nodes, t_end = P.route(view, info)
  local dwell = (info.rules and info.rules.lgm_build_ticks) or C.LGM_BUILD_TIME or 20
  local sx, sy = info.tankx / 256, info.tanky / 256
  local raced = false
  for k = 1, math.min(#ahead_list, tries) do
    local e = ahead_list[k]
    local ahead = e.j - ti
    local _, _, th = P.trip(info, nodes, t_end, sx, sy, e.mx, e.my, dwell, "out")
    local meet = th and string.format("%d/%d", math.floor(th + 0.5), math.floor(t_end + 0.5))
                 or string.format("stuck/%d", math.floor(t_end + 0.5))
    local why
    if not th or th > t_end then
      why = "strand"
    elseif o.can_reach and not o.can_reach(info, e.mx, e.my) then
      why = "strand (no walk)"
    elseif o.safe and not o.safe(info, e.mx, e.my) then
      why = "danger"
    else
      -- The trip race (an A* flood) runs for one tree a tick: the first
      -- that passes the checks above. Its refusal ends this tick's search.
      raced = true
      local r = BKO.trip(state, info, e.mx, e.my)
      if r and r.refuse then
        why = "danger (race)"
      elseif r and r.proj and r.proj.plan ~= "current" then
        why = "danger (plan=" .. tostring(r.proj.plan) .. ")"
      elseif o.refuse and o.refuse("farm_en_route", e.mx, e.my) then
        why = "danger (send check)"
      end
    end
    if why then
      log(b, now, e.mx, e.my, ahead, meet, "skip why=" .. why)
      if raced then break end
    else
      log(b, now, e.mx, e.my, ahead, meet, "ok")
      return { x = e.mx, y = e.my, action = BUILDMODE_FARM, site = "farm_en_route" }
    end
  end
  log(b, now, nil, nil, "-", nil, "skip why=none (no tree passed)")
  return nil
end

-- The take substates before the standoff: the drive the farm rides along.
local PRE_STANDOFF = { plan_position = true, approach = true }

-- C.FARM_EN_ROUTE_ONLY for the builder pool's farm rows: during an
-- attack_pill take before its standoff, a pool farm at (mx, my) must pass
-- (a), (b) and (c) above too (the pool and the send funnel run their own
-- danger checks). Returns nil (go) or the reject reason
-- "farm_en_route(why)". Logged as a FARM_EN_ROUTE line (site=pool).
function M.pool_reject(state, info, mx, my)
  local g = state and state.goal
  if not (g and g.kind == "attack_pill" and PRE_STANDOFF[g.substate or ""]) then return nil end
  local b = state.builder or {}
  local now = state.tick or 0
  local R = C.LGM_DEPLOY_DIST_REFUEL or 5
  local view = chain_view(state)
  local chain, first, nwp
  if view then chain, first, nwp = P.chain(view, info) end
  local why, ahead, meet
  if not chain then
    why = "none (no nav path)"
  else
    local ti = tank_index(first)
    local best_j, best_d
    for i = 1, nwp do
      local d = U.rdist(chain[2 * i - 1], chain[2 * i], mx, my)
      if not best_d or d < best_d then best_j, best_d = i, d end
    end
    ahead = best_j - ti
    if best_d > R then
      why = "off_path"
    elseif best_j <= ti then
      why = "behind"
    else
      local nodes, t_end = P.route(view, info)
      local dwell = (info.rules and info.rules.lgm_build_ticks) or C.LGM_BUILD_TIME or 20
      local _, _, th = P.trip(info, nodes, t_end, info.tankx / 256, info.tanky / 256, mx, my, dwell, "out")
      meet = th and string.format("%d/%d", math.floor(th + 0.5), math.floor(t_end + 0.5))
             or string.format("stuck/%d", math.floor(t_end + 0.5))
      if not th or th > t_end then why = "strand" end
    end
  end
  if why then
    log(b, now, mx, my, ahead or "-", meet, "skip why=" .. why .. " site=pool", "pool")
    return "farm_en_route(" .. why .. ")"
  end
  log(b, now, mx, my, ahead, meet, "ok site=pool", "pool")
  return nil
end

M._path_forests = path_forests   -- unit tests

return M
