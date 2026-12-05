-- =========================================================================
-- place_fallback.lua -- C.PLACE_FRONT_FALLBACK (Andrew, 2026-12-05): try to
-- build on the front line first; when that fails for a while, build as close
-- to the front as the builder can safely go, then panic build.
--
-- goals.lua eval_place_pill_strategic reaches this module with require() at
-- run time (the goals main chunk is at Lua's 200-local cap). Knob off: never
-- required, nothing here runs.
--
--   M.clock(state, info)   top of every real eval (not a harvest re-score):
--                          carry 0 clears the clock, a carry drop (a
--                          placement) restarts it, and the normal place goal
--                          being the current goal holds it at "not failing"
--                          (the front try is running).
--   M.decide(...)          after the strategic scan. Starts the clock on the
--                          first scan that did not end with the normal place
--                          goal running, then gives:
--                            nil              step 0: the normal result
--                            { mx, my, ... }  step 1: the fallback tile
--                            { row = ... }    step 2: a panic build row
--
-- "Behind the front": Euclidean tiles from the tile to the nearest front line
-- tile, the PP.near_front measure (pill_portfolio.lua: a front line tile has
-- influence and an orthogonal neighbour of the opposite sign -- the same band
-- PP.classify calls "front"). Depth 0 = on the line. A tile in enemy
-- influence counts only when it is on the line itself.
--
-- The fallback tile is a separate pick: it is not part of score_cell, so the
-- strategic heatmap mirror (hm_cell) does not change.
-- =========================================================================

local C      = require("constants")
local U      = require("util")
local cpf    = require("cpathfinder")
local PP     = require("pill_portfolio")
local print2 = require("print2")

local M = {}

-- ── The front fail clock (state._pff) ─────────────────────────────────────
--   carry   carried pills at the last clock call
--   since   brain tick the front try started failing (nil = not failing)
--   front   true while the normal place goal is the current goal
--   last    brain tick of the last decide() call (the clock pause below)
-- PLACE_FRONT_FALLBACK_GAP_TICKS: pause the clock across held time, not a
-- tuning value. When the scan returns before decide() (attack_pill goal hold,
-- spike reserve, PLACE_HOLD_UTIL, blitz) for more than this many brain ticks,
-- decide() moves `since` forward by the gap, so held time is not counted as
-- front try failing.
local PLACE_FRONT_FALLBACK_GAP_TICKS = 100
M.GAP_TICKS = PLACE_FRONT_FALLBACK_GAP_TICKS   -- test_place_front_fallback.lua
function M.clock(state, info)
  local carry = info.carried_pills or 0
  if carry < 1 then state._pff = nil; return end
  local s = state._pff
  if not s then s = { carry = carry }; state._pff = s end
  if carry < s.carry then s.since = nil end   -- a placement
  s.carry = carry
  local g = state.goal
  -- A placement trip dispatched for a fallback tile: the trip record (made in
  -- init.lua's dispatch, the first eval after it, while state.goal is still
  -- the dispatching goal) carries the band, so the harvest follow-through
  -- goal can carry _place_fallback too and does not read as a front try.
  local tr = state._place_trip
  if tr and tr.place_fallback == nil and g and g.kind == "place_pill_strategic"
     and g._place_fallback and not g.follow_through
     and g.mx == tr.mx and g.my == tr.my then
    tr.place_fallback = g._place_fallback
  end
  s.front = g ~= nil and g.kind == "place_pill_strategic"
            and not g._place_fallback and not g._place_fallback_panic
  if s.front then s.since = nil end
  -- The low-armour clock (s.low_since): ticked here, on every real eval, not
  -- in decide(). The state it times (armour and carry) is the tank's own, so
  -- it must see a refuel or a placement even while decide() is not reached
  -- (front goal running, attack_pill hold, spike reserve). Wall time from the
  -- first low eval is then "continuously low": no gap pause is needed, as any
  -- eval that sees armour > ARMOUR_LOW or carry < 2 resets it.
  if carry >= 2 and (info.armour or 40) <= C.ARMOUR_LOW then
    if not s.low_since then
      s.low_since = state.tick or 0
      print2(string.format("PLACE_FALLBACK_LOW_ARMOUR_WAIT t=%d armour=%d carry=%d wait_ticks=%d",
        s.low_since, info.armour or 0, carry, C.PLACE_FRONT_FALLBACK_LOW_ARMOUR_TICKS))
    end
  else
    s.low_since = nil
  end
end

-- Step and band from the clock: step 0 (front try), or step 1 with band N.
function M.step_of(state)
  local s = state._pff
  if not (s and s.since) then return 0, 0, 0 end
  local ft = (state.tick or 0) - s.since
  local try = C.PLACE_FRONT_FALLBACK_TRY_TICKS
  if ft < try then return 0, 0, ft end
  local st = C.PLACE_FRONT_FALLBACK_STEP_TILES
  local band = st * (1 + math.floor((ft - try) / C.PLACE_FRONT_FALLBACK_STEP_TICKS))
  if band > C.PLACE_FRONT_FALLBACK_MAX_TILES then band = C.PLACE_FRONT_FALLBACK_MAX_TILES end
  return 1, band, ft
end

-- Depth behind the front (0..band), or nil when the tile is outside the band.
function M.depth(cx, cy, band)
  local inf = cpf.influence_at(cx, cy)
  if inf < 0 then
    return PP.on_front_line(cx, cy) and 0 or nil
  end
  if not PP.near_front(cx, cy, band) then return nil end
  for r = 0, band - 1 do
    if PP.near_front(cx, cy, r) then return r end
  end
  return band
end

-- Live hostile / neutral pills in this bot's world model (the builder walk
-- test in builder.place_tile_check counts both).
local function danger_pills(world)
  local out = {}
  for _, p in pairs(world.pills or {}) do
    if (p.owner == "hostile" or p.owner == "neutral") and not p.in_tank
       and (p.health or 0) > 0 and p.mx then
      out[#out + 1] = p
    end
  end
  return out
end

-- Why a tile in the band is not safe, or nil. ets = perception's enemy_tanks
-- (own view + team pill views: no tank this bot cannot see).
function M.unsafe(cx, cy, ets, pills)
  local et = C.PLACE_FRONT_FALLBACK_ENEMY_TILES
  local et2 = et * et
  for i = 1, #ets do
    local e = ets[i]
    local dx, dy = e.mx - cx, e.my - cy
    if dx * dx + dy * dy < et2 then return "enemy_tank" end
  end
  local r = C.PILL_FIRE_RANGE or 8
  local r2 = r * r
  for i = 1, #pills do
    local p = pills[i]
    local dx, dy = p.mx - cx, p.my - cy
    if dx * dx + dy * dy <= r2 then return "pill_range" end
  end
  return nil
end

-- The step 1 pick: the safe band tile closest to the front, ties to the one
-- closer to our tank. Scans the strategic scan's square (sq_mx, sq_my, sq_r).
-- excl(cx, cy) = the scan's reposition-origin exclusion; blitz_lines and
-- tchk_on are the scan's own per-tile skips. Returns mx, my, depth, tank
-- distance, candidates in the band, and how many were unsafe.
function M.pick(state, world, info, tmx, tmy, sq_mx, sq_my, sq_r, band, excl, blitz_lines, tchk_on)
  local builder = require("builder")
  local squad   = require("squad")
  local now     = state.tick or 0
  local blocked = state.blocked
  local MAPW    = C.MAP_W
  local ets     = (state.perc and state.perc.enemy_tanks) or {}
  local pills   = danger_pills(world)
  local cands, n_band, n_unsafe = {}, 0, 0
  for dy = -sq_r, sq_r do
    for dx = -sq_r, sq_r do
      local cx, cy = U.mclamp(sq_mx + dx), U.mclamp(sq_my + dy)
      if U.is_placeable(cx, cy, world) then
        local bu = blocked and blocked[cy * MAPW + cx]
        if not (bu and now < bu) and not excl(cx, cy) then
          local d = M.depth(cx, cy, band)
          if d then
            n_band = n_band + 1
            if M.unsafe(cx, cy, ets, pills) then
              n_unsafe = n_unsafe + 1
            elseif not (blitz_lines and squad.tile_on_blitz_line(world, blitz_lines, cx, cy, now))
                   and not (tchk_on and builder.place_tile_check(state, world, info, cx, cy, now, true)) then
              local ex, ey = cx - tmx, cy - tmy
              cands[#cands + 1] = { cx, cy, d, ex * ex + ey * ey }
            end
          end
        end
      end
    end
  end
  table.sort(cands, function(a, b)
    if a[3] ~= b[3] then return a[3] < b[3] end
    if a[4] ~= b[4] then return a[4] < b[4] end
    if a[2] ~= b[2] then return a[2] < b[2] end
    return a[1] < b[1]
  end)
  -- Legal + builder reachable (mine, map edge, walk): the first few only.
  for i = 1, math.min(#cands, 8) do
    local c = cands[i]
    if builder.place_tile_valid(info, world, c[1], c[2]) then
      return c[1], c[2], c[3], math.sqrt(c[4]), n_band, n_unsafe
    end
  end
  return nil, nil, nil, nil, n_band, n_unsafe
end

-- Step 2: the panic build row, the same spot search and goal as the panic
-- branch of eval_place_pill_strategic (builder.guard_build_spot, cost 1,
-- _place_forced). Direction: nearest seen enemy tank, else nearest hostile
-- pill, else north. nil when the search finds no spot.
local function panic_row(state, world, info, tmx, tmy, why, band, ft)
  local builder = require("builder")
  local thx, thy, bd = nil, nil, math.huge
  for _, e in ipairs((state.perc and state.perc.enemy_tanks) or {}) do
    local d = U.edist(tmx, tmy, e.mx, e.my)
    if d < bd then thx, thy, bd = e.mx, e.my, d end
  end
  if not thx then
    for _, p in pairs(world.pills or {}) do
      if p.owner == "hostile" and not p.in_tank and p.mx then
        local d = U.edist(tmx, tmy, p.mx, p.my)
        if d < bd then thx, thy, bd = p.mx, p.my, d end
      end
    end
  end
  if not thx then thx, thy = tmx, tmy - 4 end
  local bx, by, tier = builder.guard_build_spot(world, info, tmx, tmy, thx, thy, state)
  if not bx then return nil end
  return {
    cost = 1,
    goal = { kind = "place_pill_strategic", mx = bx, my = by,
             wx = U.m2w(bx), wy = U.m2w(by), _place_forced = true,
             _place_fallback_panic = true },
    desc = BRAIN_POOL_VIZ and string.format(
           "fallback_panic@(%d,%d) cost{1} why=%s band=%d front_fail=%dt tier=%d thr@(%d,%d) (PLACE_FRONT_FALLBACK step 2: guard_build_spot)",
           bx, by, why, band, ft, tier or 0, thx, thy) or "",
  }
end

-- One line per change of (step, band, pick or why).
local function log_line(state, step, band, carry, ft, mx, my, why)
  local s = state._pff
  local key = string.format("%d:%d:%s:%s:%s", step, band, tostring(mx), tostring(my),
                            mx and "" or why)
  if s.log == key then return end
  s.log = key
  if mx then
    print2(string.format("PLACE_FALLBACK t=%d step=%d band=%d carry=%d front_fail_ticks=%d pick=(%d,%d) why=%s",
      state.tick or 0, step, band, carry, ft, mx, my, why))
  else
    print2(string.format("PLACE_FALLBACK_HOLD t=%d step=%d band=%d carry=%d front_fail_ticks=%d why=%s",
      state.tick or 0, step, band, carry, ft, why))
  end
end

-- After the strategic scan. usable = the scan has a spot the normal row can
-- offer (passes the score floor). vote = focus_vote (M.spike.vote).
function M.decide(state, world, info, tmx, tmy, sq_mx, sq_my, sq_r, usable,
                  excl, blitz_lines, tchk_on, vote)
  local s = state._pff
  if not s or s.front then return nil end
  local now = state.tick or 0
  if s.since and s.last and now - s.last > PLACE_FRONT_FALLBACK_GAP_TICKS then
    s.since = s.since + (now - s.last)
  end
  s.last = now
  if not s.since then s.since = now end
  -- A bot that still owes focused spike plan tiles keeps its pills for them.
  if vote and vote.my_tiles(state, info) then return nil end
  local carry = info.carried_pills or 0
  local step, band, ft = M.step_of(state)
  -- Low armour with >= 2 pills panics only after LOW_ARMOUR_TICKS of it
  -- (clock() keeps s.low_since): refuel gets the first chance.
  local low = s.low_since ~= nil
              and now - s.low_since >= C.PLACE_FRONT_FALLBACK_LOW_ARMOUR_TICKS
  if step == 0 and not low then return nil end
  if low then
    local why = string.format("armour %d<=%d carry %d>=2 low since t=%d (wait %dt)",
      info.armour or 0, C.ARMOUR_LOW, carry, s.low_since, C.PLACE_FRONT_FALLBACK_LOW_ARMOUR_TICKS)
    local row = panic_row(state, world, info, tmx, tmy, "armour_low", band, ft)
    if row then
      log_line(state, 2, band, carry, ft, row.goal.mx, row.goal.my, why)
      return { row = row }
    end
    log_line(state, 2, band, carry, ft, nil, nil, why .. ", panic spot none")
    if step == 0 then return nil end
  end
  local mx, my, d, td, nb, nu = M.pick(state, world, info, tmx, tmy, sq_mx, sq_my, sq_r,
                                       band, excl, blitz_lines, tchk_on)
  if mx then
    log_line(state, 1, band, carry, ft, mx, my,
      string.format("closest_to_front depth=%d tank_d=%.1f band_tiles=%d unsafe=%d%s",
        d, td, nb, nu, usable and " (front spot never won)" or ""))
    return { mx = mx, my = my, depth = d, band = band, ft = ft, td = td }
  end
  if band >= C.PLACE_FRONT_FALLBACK_MAX_TILES then
    local why = string.format("band %d max, no safe tile (band_tiles=%d unsafe=%d)", band, nb, nu)
    local row = panic_row(state, world, info, tmx, tmy, "band_max", band, ft)
    if row then
      log_line(state, 2, band, carry, ft, row.goal.mx, row.goal.my, why)
      return { row = row }
    end
    log_line(state, 2, band, carry, ft, nil, nil, why .. ", panic spot none")
    return nil
  end
  log_line(state, 1, band, carry, ft, nil, nil,
    string.format("no safe tile in band (band_tiles=%d unsafe=%d)", nb, nu))
  return nil
end

return M
