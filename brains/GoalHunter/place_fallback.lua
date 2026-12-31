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
--
-- C.PLACE_DEEP_SEA_REJECT (bug fix 2026-12-10, debug session
-- 20261209_235434_1_helm100c_g016 bot1 t=6247): the pick and the cached-pick
-- re-check skip a tile that sea_penalty.lua SP.rej rejects (deep sea within
-- PLACE_DEEP_SEA_PENALTY_RADIUS, no base / start within PLACE_DEEP_SEA_
-- EXEMPT_RADIUS), the same test score_cell makes in the strategic scan.
-- Before this, the fallback put a pill at (145,124) with deep sea 1 tile
-- off. dsp = the scan's sea context (goals.lua fnt.dsp), passed only when
-- the reject knob is on; nil (knob off, turtle) = the old pick.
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

-- C.PLACE_FALLBACK_FREE_CLOCK (Andrew, 2026-12-28): the clock runs only while
-- the bot is free to build. clock() moves `since` forward by the time since
-- the last eval when, over that time, one of these was true:
--   * the builder was out of the tank now or at the last eval;
--   * the last eval did not reach decide() (a hold, or no row), or no eval
--     ran for more than GAP_TICKS;
--   * the current goal was one of BUSY. This pause alone is capped: after
--     PLACE_FALLBACK_BUSY_MAX_TICKS of it the clock runs again, so a bot that
--     is never free still gets rid of its pill.
-- Extra fields of state._pff:
--   ct       brain tick of the last clock() call
--   reached  decide() ran in the last eval
--   out      the builder was out of the tank at the last eval
--   busy     BUSY ticks paused since the clock started
local BUSY = {
  attack_pill = true, attack_tank = true, attack_base = true, kill_lgm = true,
  refuel_at_base = true, flee_to_base = true, flee_pill = true,
  take_cover = true, capture_pill = true, capture_base = true,
  repair_pill = true,
}
local function free_clock(state, info, s, g)
  local now = state.tick or 0
  local dt = now - (s.ct or now)
  local reached = s.reached
  local out = info.man_status ~= C.LGM_INTANK
  local was_out = s.out
  s.ct, s.reached, s.out = now, false, out
  if not s.since then s.busy, s.why = 0, nil; return end
  if dt <= 0 then return end
  local why
  if out or was_out then why = "builder_out"
  elseif not reached or dt > PLACE_FRONT_FALLBACK_GAP_TICKS then why = "held"
  elseif g and BUSY[g.kind] then
    if (s.busy or 0) < C.PLACE_FALLBACK_BUSY_MAX_TICKS then
      why = g.kind
      s.busy = (s.busy or 0) + dt
    end
  end
  if why then s.since = s.since + dt end
  if why ~= s.why then
    s.why = why
    print2(string.format("PLACE_FALLBACK_CLOCK t=%d %s front_fail_ticks=%d busy=%d/%d",
      now, why and ("paused why=" .. why) or "runs", now - s.since,
      s.busy or 0, C.PLACE_FALLBACK_BUSY_MAX_TICKS))
  end
end
function M.clock(state, info)
  local carry = info.carried_pills or 0
  if carry < 1 then state._pff = nil; return end
  local s = state._pff
  if not s then s = { carry = carry }; state._pff = s end
  local dropped = carry < s.carry
  if dropped then s.since = nil end   -- a placement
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
  if C.PLACE_FALLBACK_FREE_CLOCK then free_clock(state, info, s, g) end
  -- The low-armour clock (s.low_since): ticked here, on every real eval, not
  -- in decide(). The state it times (armour and carry) is the tank's own, so
  -- it must see a refuel or a placement even while decide() is not reached
  -- (front goal running, attack_pill hold, spike reserve). Wall time from the
  -- first low eval is then "continuously low": no gap pause is needed, as any
  -- eval that sees armour > ARMOUR_LOW or carry < 2 resets it.
  -- s.low_wait: the wait in force. The first pill waits LOW_ARMOUR_TICKS
  -- (30 s). A pill placed while the panic was due (the low-armour drop)
  -- restarts the clock with LOW_ARMOUR_NEXT_TICKS (10 s) for the next pill.
  if carry >= 2 and (info.armour or 40) <= C.ARMOUR_LOW then
    local now = state.tick or 0
    local which
    if not s.low_since then
      s.low_wait = C.PLACE_FRONT_FALLBACK_LOW_ARMOUR_TICKS
      which = "first"
    elseif dropped and now - s.low_since >= s.low_wait then
      s.low_wait = C.PLACE_FRONT_FALLBACK_LOW_ARMOUR_NEXT_TICKS
      which = "next"
    end
    if which then
      s.low_since = now
      print2(string.format("PLACE_FALLBACK_LOW_ARMOUR_WAIT t=%d armour=%d carry=%d wait_ticks=%d wait=%s",
        now, info.armour or 0, carry, s.low_wait, which))
    end
  else
    s.low_since, s.low_wait = nil, nil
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
-- test in builder.place_tile_check counts both). Fills buf (state-owned,
-- reused) and returns it: no table per call.
local function danger_pills(world, buf)
  local n, old = 0, #buf
  for _, p in pairs(world.pills or {}) do
    if (p.owner == "hostile" or p.owner == "neutral") and not p.in_tank
       and (p.health or 0) > 0 and p.mx then
      n = n + 1
      buf[n] = p
    end
  end
  for i = n + 1, old do buf[i] = nil end
  return buf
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

-- Live friendly / allied pills on the map (not in a tank, not dead): the
-- C.PLACE_FALLBACK_SPACING test. Fills buf like danger_pills.
local function own_pills(world, buf)
  local n, old = 0, #buf
  for _, p in pairs(world.pills or {}) do
    if (p.owner == "friendly" or p.owner == "allied") and not p.in_tank
       and (p.health or 0) > 0 and p.mx then
      n = n + 1
      buf[n] = p
    end
  end
  for i = n + 1, old do buf[i] = nil end
  return buf
end

-- Nearest own pill distance, U.rdist (the strategic scorer's spacing
-- term, goals.lua nearest_friendly_pill_dist; Manhattan with
-- C.RANGE_EUCLID off). math.huge = none.
local function own_pill_dist(cx, cy, own)
  local best = math.huge
  for i = 1, #own do
    local p = own[i]
    local d = U.rdist(cx, cy, p.mx, p.my)
    if d < best then best = d end
  end
  return best
end

-- The spacing value, the scorer's choice: PILL_PLACE_TURTLE_SPACING in
-- turtle mode, else STRATEGIC_PLACE_PILL_SPACING.
function M.spacing()
  if C.PILL_PLACE_TURTLE == true then return C.PILL_PLACE_TURTLE_SPACING end
  return C.STRATEGIC_PLACE_PILL_SPACING
end

-- The pick keeps only its best PICK_N candidates (the validity pass below
-- looks at no more), in a running sorted list. Order: spacing class, then
-- spacing key, then depth, then tank distance, then row, then column.
-- Class / key (C.PLACE_FALLBACK_SPACING): class 0 = nearest own pill >= the
-- spacing value (key 0), class 1 = closer (key = -distance: farthest
-- first). Knob off: class and key are 0 for every tile, so the order is the
-- old one (depth, tank distance, row, column).
local PICK_N = 8
local NO_TANKS = {}
local function before(c1, p1, d1, t1, y1, x1, c2, p2, d2, t2, y2, x2)
  if c1 ~= c2 then return c1 < c2 end
  if p1 ~= p2 then return p1 < p2 end
  if d1 ~= d2 then return d1 < d2 end
  if t1 ~= t2 then return t1 < t2 end
  if y1 ~= y2 then return y1 < y2 end
  return x1 < x2
end

-- Reused pick buffers (state._pfb): the candidate list and the pill list.
local function bufs(state)
  local b = state._pfb
  if not b then
    b = { x = {}, y = {}, d = {}, t = {}, c = {}, p = {}, pills = {}, own = {},
          sea = { n = 0 } }
    state._pfb = b
  end
  return b
end

-- The step 1 pick: the safe band tile closest to the front, ties to the one
-- closer to our tank. Scans the strategic scan's square (sq_mx, sq_my, sq_r).
-- excl(cx, cy) = the scan's reposition-origin exclusion; blitz_lines and
-- tchk_on are the scan's own per-tile skips. Returns mx, my, depth, tank
-- distance, candidates in the band, how many were unsafe, and (knob
-- C.PLACE_FALLBACK_SPACING on, a tile picked) the nearest own pill distance
-- and the spacing class (0 spaced, 1 not).
-- C.PLACE_FALLBACK_SPACING (Andrew, 2026-12-05): a tile >= M.spacing()
-- (Manhattan) from every live friendly / allied pill beats every closer
-- tile; with no such tile, the largest nearest-pill distance wins. Then
-- depth, tank distance, row, column as before.
-- Cost: the band test is one PP.near_front call per tile; the exact depth
-- (more near_front calls) is found only for safe tiles, and only up to the
-- depth of the current 8th best (PP.near_front grows with the radius, so a
-- tile not near the front at that radius cannot enter the list).
-- dsp (C.PLACE_DEEP_SEA_REJECT on, else nil): a band tile SP.rej rejects is
-- skipped before the safety test; b.sea counts the skips for the log (n,
-- first x / y / d), reset on every full pick.
function M.pick(state, world, info, tmx, tmy, sq_mx, sq_my, sq_r, band, excl, blitz_lines, tchk_on, dsp)
  local builder = require("builder")
  local squad   = require("squad")
  local now     = state.tick or 0
  local blocked = state.blocked
  local MAPW    = C.MAP_W
  local ets     = (state.perc and state.perc.enemy_tanks) or NO_TANKS
  local b       = bufs(state)
  local pills   = danger_pills(world, b.pills)
  local kx, ky, kd, kt, kc, kp = b.x, b.y, b.d, b.t, b.c, b.p
  local nc, n_band, n_unsafe = 0, 0, 0
  local sea = b.sea
  sea.n, sea.x, sea.y, sea.d = 0, nil, nil, nil
  local SP = dsp and require("sea_penalty")
  local own, gap
  if C.PLACE_FALLBACK_SPACING then
    own = own_pills(world, b.own)
    gap = M.spacing()
  end
  for dy = -sq_r, sq_r do
    for dx = -sq_r, sq_r do
      local cx, cy = U.mclamp(sq_mx + dx), U.mclamp(sq_my + dy)
      if U.is_placeable(cx, cy, world) then
        local bu = blocked and blocked[cy * MAPW + cx]
        if not (bu and now < bu) and not excl(cx, cy) then
          -- In the band? (M.depth's first test.) d = 0 is exact for a tile
          -- in enemy influence; nil = in the band, depth not yet known.
          local inb, d
          if cpf.influence_at(cx, cy) < 0 then
            inb = PP.on_front_line(cx, cy)
            d = 0
          else
            inb = PP.near_front(cx, cy, band)
          end
          if inb then
            n_band = n_band + 1
            if dsp and SP.rej(dsp, cx, cy, sea) then
              -- C.PLACE_DEEP_SEA_REJECT: deep sea too close (counted in sea).
            elseif M.unsafe(cx, cy, ets, pills) then
              n_unsafe = n_unsafe + 1
            elseif not (blitz_lines and squad.tile_on_blitz_line(world, blitz_lines, cx, cy, now))
                   and not (tchk_on and builder.place_tile_check(state, world, info, cx, cy, now, true)) then
              -- Spacing class / key (0, 0 with the knob off).
              local c, p = 0, 0
              if own then
                local pd = own_pill_dist(cx, cy, own)
                if pd < gap then c, p = 1, -pd end
              end
              -- The depth search limit: a tile whose class / key ties the
              -- current 8th best needs a depth <= its depth to enter; a
              -- better class / key enters at any depth; a worse one never.
              local lim = band
              local skip = false
              if nc == PICK_N then
                local c8, p8 = kc[nc], kp[nc]
                if c > c8 or (c == c8 and p > p8) then
                  skip = true
                elseif c == c8 and p == p8 and kd[nc] < band then
                  lim = kd[nc]
                end
              end
              if not d and not skip then
                for r = 0, lim - 1 do
                  if PP.near_front(cx, cy, r) then d = r; break end
                end
                if not d then
                  if lim == band then d = band
                  elseif PP.near_front(cx, cy, lim) then d = lim end
                end
              end
              if d and not skip then
                local ex, ey = cx - tmx, cy - tmy
                local t = ex * ex + ey * ey
                if nc < PICK_N
                   or before(c, p, d, t, cy, cx, kc[nc], kp[nc], kd[nc], kt[nc], ky[nc], kx[nc]) then
                  local i = (nc < PICK_N) and nc + 1 or nc
                  if nc < PICK_N then nc = nc + 1 end
                  while i > 1 and before(c, p, d, t, cy, cx, kc[i - 1], kp[i - 1], kd[i - 1],
                                         kt[i - 1], ky[i - 1], kx[i - 1]) do
                    kx[i], ky[i], kd[i], kt[i] = kx[i - 1], ky[i - 1], kd[i - 1], kt[i - 1]
                    kc[i], kp[i] = kc[i - 1], kp[i - 1]
                    i = i - 1
                  end
                  kx[i], ky[i], kd[i], kt[i] = cx, cy, d, t
                  kc[i], kp[i] = c, p
                end
              end
            end
          end
        end
      end
    end
  end
  -- Legal + builder reachable (mine, map edge, walk): the first few only.
  for i = 1, nc do
    if builder.place_tile_valid(info, world, kx[i], ky[i]) then
      if own then
        return kx[i], ky[i], kd[i], math.sqrt(kt[i]), n_band, n_unsafe,
               own_pill_dist(kx[i], ky[i], own), kc[i]
      end
      return kx[i], ky[i], kd[i], math.sqrt(kt[i]), n_band, n_unsafe
    end
  end
  return nil, nil, nil, nil, n_band, n_unsafe
end

-- The pick cache (state._pff.pick). Andrew approved caching the pick,
-- 2026-12-05: the full pick runs at most once per
-- PLACE_FRONT_FALLBACK_PICK_CACHE_TICKS while the fallback goal is current.
-- It runs again early when the band, the carry, the scan square or the tank
-- tile (more than PICK_CACHE_MOVE_TILES: the pick prefers tiles near the
-- tank) changes, or when the cached tile fails the one-tile re-check below.
-- A "no tile" result is cached too, with the same key.
local PICK_CACHE_MOVE_TILES = 2   -- tank move (Euclidean tiles) that drops the cache
M.PICK_CACHE_MOVE_TILES = PICK_CACHE_MOVE_TILES   -- test_place_front_fallback.lua

-- The cached tile still passes every per-tile test the pick made: not
-- blocked or excluded, still in the band at the same depth, safe (enemy
-- tanks, pill range), off blitz lines, place_tile_check, place_tile_valid.
-- C.PLACE_FALLBACK_SPACING on: a cached spaced tile (class 0) that a new own
-- pill made unspaced, or a class 1 tile whose nearest own pill came closer,
-- fails too (the full pick runs again). Returns ok, nearest own pill
-- distance, class (the last two only with the knob on).
-- dsp (C.PLACE_DEEP_SEA_REJECT on): a tile SP.rej rejects fails too, so the
-- full pick runs again (and counts it in its PLACE_DEEP_SEA_REJECT line).
local function still_ok(state, world, info, k, band, excl, blitz_lines, tchk_on, now, dsp)
  local mx, my = k.mx, k.my
  local blocked = state.blocked
  local bu = blocked and blocked[my * C.MAP_W + mx]
  if (bu and now < bu) or excl(mx, my) then return false end
  if M.depth(mx, my, band) ~= k.d then return false end
  if dsp and require("sea_penalty").rej(dsp, mx, my) then return false end
  local ets = (state.perc and state.perc.enemy_tanks) or NO_TANKS
  if M.unsafe(mx, my, ets, danger_pills(world, bufs(state).pills)) then return false end
  if blitz_lines and require("squad").tile_on_blitz_line(world, blitz_lines, mx, my, now) then
    return false
  end
  local builder = require("builder")
  if tchk_on and builder.place_tile_check(state, world, info, mx, my, now, true) then
    return false
  end
  if not builder.place_tile_valid(info, world, mx, my) then return false end
  if C.PLACE_FALLBACK_SPACING and k.pc then
    local pd = own_pill_dist(mx, my, own_pills(world, bufs(state).own))
    local c = (pd < M.spacing()) and 1 or 0
    if c > k.pc or (c == 1 and pd < k.pd) then return false end
    return true, pd, c
  end
  return true
end

function M.pick_cached(state, world, info, tmx, tmy, sq_mx, sq_my, sq_r, band, excl, blitz_lines, tchk_on, dsp)
  local s = state._pff
  local now = state.tick or 0
  local carry = info.carried_pills or 0
  local k = s and s.pick
  if k and now >= k.tick and now - k.tick < C.PLACE_FRONT_FALLBACK_PICK_CACHE_TICKS
     and k.band == band and k.carry == carry
     and k.sq_mx == sq_mx and k.sq_my == sq_my and k.sq_r == sq_r then
    local ex, ey = tmx - k.tmx, tmy - k.tmy
    if ex * ex + ey * ey <= PICK_CACHE_MOVE_TILES * PICK_CACHE_MOVE_TILES then
      if not k.mx then
        return nil, nil, nil, nil, k.nb, k.nu
      end
      local ok, pd, pc = still_ok(state, world, info, k, band, excl, blitz_lines, tchk_on, now, dsp)
      if ok then
        local fx, fy = k.mx - tmx, k.my - tmy
        return k.mx, k.my, k.d, math.sqrt(fx * fx + fy * fy), k.nb, k.nu, pd, pc
      end
    end
  end
  local mx, my, d, td, nb, nu, pd, pc = M.pick(state, world, info, tmx, tmy, sq_mx, sq_my, sq_r,
                                               band, excl, blitz_lines, tchk_on, dsp)
  if s then
    if not k then k = {}; s.pick = k end
    k.tick, k.band, k.carry = now, band, carry
    k.sq_mx, k.sq_my, k.sq_r = sq_mx, sq_my, sq_r
    k.tmx, k.tmy = tmx, tmy
    k.mx, k.my, k.d, k.nb, k.nu = mx, my, d, nb, nu
    k.pd, k.pc = pd, pc
  end
  return mx, my, d, td, nb, nu, pd, pc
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
             _place_fallback_panic = true, _panic_build = true },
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
-- dsp = the scan's deep-sea context when C.PLACE_DEEP_SEA_REJECT is on
-- (goals.lua: fnt.dsr and fnt.dsp), else nil.
function M.decide(state, world, info, tmx, tmy, sq_mx, sq_my, sq_r, usable,
                  excl, blitz_lines, tchk_on, vote, dsp)
  local s = state._pff
  if not s or s.front then return nil end
  local now = state.tick or 0
  -- A bot that still owes focused spike plan tiles keeps its pills for them.
  -- Checked before s.last is set: the plan hold is held time like the holds
  -- that return before decide(), so the gap pause below covers it.
  if vote and vote.my_tiles(state, info) then return nil end
  s.reached = true   -- C.PLACE_FALLBACK_FREE_CLOCK: clock() does the pausing
  if not C.PLACE_FALLBACK_FREE_CLOCK
     and s.since and s.last and now - s.last > PLACE_FRONT_FALLBACK_GAP_TICKS then
    s.since = s.since + (now - s.last)
  end
  s.last = now
  if not s.since then s.since = now end
  local carry = info.carried_pills or 0
  local step, band, ft = M.step_of(state)
  -- Low armour with >= 2 pills panics only after s.low_wait of it (clock()
  -- keeps s.low_since / s.low_wait: LOW_ARMOUR_TICKS for the first pill,
  -- LOW_ARMOUR_NEXT_TICKS after each low-armour drop): refuel gets the first
  -- chance.
  local low = s.low_since ~= nil
              and now - s.low_since >= s.low_wait
  if step == 0 and not low then return nil end
  if low then
    local why = string.format("armour %d<=%d carry %d>=2 low since t=%d (wait %dt)",
      info.armour or 0, C.ARMOUR_LOW, carry, s.low_since, s.low_wait)
    local row = panic_row(state, world, info, tmx, tmy, "armour_low", band, ft)
    if row then
      log_line(state, 2, band, carry, ft, row.goal.mx, row.goal.my, why)
      return { row = row }
    end
    log_line(state, 2, band, carry, ft, nil, nil, why .. ", panic spot none")
    if step == 0 then return nil end
  end
  local mx, my, d, td, nb, nu, pd, pc = M.pick_cached(state, world, info, tmx, tmy, sq_mx, sq_my, sq_r,
                                       band, excl, blitz_lines, tchk_on, dsp)
  -- C.PLACE_DEEP_SEA_REJECT: band tiles the last full pick skipped for deep
  -- sea. One PLACE_DEEP_SEA_REJECT site=front_fallback line (edge-triggered)
  -- and " deep_sea=N" on the PLACE_FALLBACK reason. "" with the knob off or
  -- no tile skipped (the old text).
  local dsx = ""
  if dsp then
    local sea = bufs(state).sea
    if sea.n > 0 then dsx = string.format(" deep_sea=%d", sea.n) end
    require("sea_penalty").log_rej(state, sea, now, mx, my, "front_fallback")
  end
  if mx then
    -- C.PLACE_FALLBACK_SPACING on: nearest own pill distance (Manhattan,
    -- "none" = no own pill) and the spacing class, appended at the end.
    local sp = ""
    if pc then
      sp = string.format(" own_pill_d=%s spacing=%d class=%d",
        pd == math.huge and "none" or tostring(pd), M.spacing(), pc)
    end
    log_line(state, 1, band, carry, ft, mx, my,
      string.format("closest_to_front depth=%d tank_d=%.1f band_tiles=%d unsafe=%d%s%s%s",
        d, td, nb, nu, dsx, usable and " (front spot never won)" or "", sp))
    return { mx = mx, my = my, depth = d, band = band, ft = ft, td = td }
  end
  if band >= C.PLACE_FRONT_FALLBACK_MAX_TILES then
    local why = string.format("band %d max, no safe tile (band_tiles=%d unsafe=%d%s)", band, nb, nu, dsx)
    local row = panic_row(state, world, info, tmx, tmy, "band_max", band, ft)
    if row then
      log_line(state, 2, band, carry, ft, row.goal.mx, row.goal.my, why)
      return { row = row }
    end
    log_line(state, 2, band, carry, ft, nil, nil, why .. ", panic spot none")
    return nil
  end
  log_line(state, 1, band, carry, ft, nil, nil,
    string.format("no safe tile in band (band_tiles=%d unsafe=%d%s)", nb, nu, dsx))
  return nil
end

return M
