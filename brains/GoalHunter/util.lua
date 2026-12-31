local function __idiv(a,b) return math.floor(a/b) end
local bit = require('bitcompat')
-- =========================================================================
-- GoalHunter/util.lua — coordinate conversion, trig, distance helpers
-- =========================================================================

local C       = require("constants")
local metrics = require("metrics")
local changes = require("changes")
local print2  = require("print2")
local LP      = require("live_physics")
-- viz is required for line_walk's optional debug-overlay drawing.
-- It must come AFTER changes/metrics to keep the load order stable
-- (no circular requires; viz doesn't pull anything from util).
local viz     = require("viz")

local M = {}

function M.w2m(w)   return bit.rshift(w, 8)          end
function M.m2w(m)   return bit.bor((bit.lshift(m, 8)), 0x80) end

-- The SHELLS_LOW line where it gates or prices an ATTACK: SHELLS_LOW, capped
-- at SIDE_SHELLS_LOW_CAP when that is > 0 (the horde side). Read live, so a
-- side word handed mid-round lands on the next call. The refuel watermarks
-- read C.SHELLS_LOW directly and are not capped.
function M.attack_shells_low()
  local cap = C.SIDE_SHELLS_LOW_CAP or 0
  if cap > 0 and cap < C.SHELLS_LOW then return cap end
  return C.SHELLS_LOW
end

-- Terrain cache: detect changes and notify pathfinder via changes.terrain.
-- Exposed as M.terrain_prev for consumers that need "what terrain have we
-- seen at tile X" (fog-of-war lookup). Mutated in place on reset so the
-- exposed reference stays valid.
local terrain_prev = {}   -- mkey -> last seen terrain type
M.terrain_prev = terrain_prev

function M.reset()
  for k in pairs(terrain_prev) do terrain_prev[k] = nil end
end

function M.ttype(mx, my)
  metrics.inc("get_terrain")
  local raw = get_terrain(mx, my)
  local tt  = bit.band(raw, TERRAIN_MASK)
  local key = my * 256 + mx
  local prev = terrain_prev[key]
  if prev ~= nil and prev ~= tt then
    changes.terrain[#changes.terrain + 1] = key
  end
  terrain_prev[key] = tt
  return tt
end

function M.traw(mx, my)
  metrics.inc("get_terrain")
  local raw = get_terrain(mx, my)
  local tt  = bit.band(raw, TERRAIN_MASK)
  local key = my * 256 + mx
  local prev = terrain_prev[key]
  if prev ~= nil and prev ~= tt then
    changes.terrain[#changes.terrain + 1] = key
  end
  terrain_prev[key] = tt
  return raw
end

-- M.ttype_peek(mx, my) — terrain type with NO change detection.
--
-- M.ttype and M.traw above are DETECTORS, not readers: each call primes
-- terrain_prev for that tile and, when the tile has moved since the last call
-- ON THAT TILE, pushes its key into changes.terrain — which threat.lua's
-- check_terrain_dirty turns into a pill-danger recompute around the tile.
-- The set of tiles the brain has "looked at", and when, is therefore part of
-- the brain's state.
--
-- That makes ttype/traw ILLEGAL from debug-only or viz-gated code. The
-- recorded (-brain-debug) brain runs blocks that lua_strip deletes from opt/,
-- so it primes tiles the production brain never touches, and the two play
-- different games. Found 2026-09-06: ONE call, in init.lua's
-- stop_predict_live overlay, reading the tank tile's terrain for a speed cap.
-- It moved threat.pill_at under the tank (6.92 -> 6.15 at brain tick 205 on
-- seed 4242), which moved imdanger, which moved the steering.
--
-- Debug overlays, print2 arguments and anything else inside
-- `if BRAIN_DEBUG_MODE` or `viz.is_on(...)` read terrain through THIS.
-- threat.lua has its own copy of the same idea (raw_tt) for the same reason.
function M.ttype_peek(mx, my)
  return bit.band(get_terrain(mx, my), TERRAIN_MASK)
end

-- -------------------------------------------------------------------------
-- DEATH line record (DEBUG ONLY, observation only). init.lua calls these
-- from inside `if BRAIN_DEBUG_MODE` blocks; nothing else reads rec, so the
-- bot plays the same with or without them.
--
-- death_log_observe(rec, info, now) runs every think, dead or alive:
--   * a new player number (a slot move) drops the old tank's record, so
--     the next death is not reported with another tank's place;
--   * it latches this tick's EVENT_TANK_KILLED addressed to us;
--   * on an alive tick it keeps the tank's place, armour and haul, but
--     only when the tank has a place on the map. The first think after a
--     Bot Host handover can come before the first real snapshot, with no
--     tank place (0,0) and default armour; that is not a life.
--
-- death_log_should_report(rec) is true when this brain saw its tank alive
-- since the last death. It is false when the brain took over a tank that
-- was already dead (a slot move or a Bot Host handover): the old brain
-- logged that death, and the new one has no place or goal to name.
-- -------------------------------------------------------------------------
function M.death_log_observe(rec, info, now)
  local me = info.player_number
  if rec.pn ~= me then
    rec.pn = me
    rec.alive_tick, rec.alive_mx, rec.alive_my = nil, nil, nil
    rec.alive_armour, rec.alive_carry, rec.drop_tick = nil, nil, nil
    rec.evt_tick, rec.evt_cause, rec.evt_killer, rec.evt_carry = nil, nil, nil, nil
  end
  if info.events and me ~= nil then
    for _, ev in ipairs(info.events) do
      local d = ev.data
      -- data = [killer, killed, deathCause, carriedPills]
      if ev.type == EVENT_TANK_KILLED and d and d[2] == me then
        rec.evt_cause  = d[3]
        rec.evt_killer = d[1]
        rec.evt_tick   = now
        -- 4th data byte = how many pillboxes we were hauling when we died.
        rec.evt_carry  = d[4]
      end
    end
  end
  local tx, ty = info.tankx or 0, info.tanky or 0
  if not info.dead and tx > 0 and ty > 0 then
    local arm = info.armour or 0
    if rec.alive_armour ~= nil and arm < rec.alive_armour then
      rec.drop_tick = now
    end
    rec.alive_tick   = now
    rec.alive_mx     = bit.rshift(tx, 8)
    rec.alive_my     = bit.rshift(ty, 8)
    rec.alive_armour = arm
    -- Carried pills as of the last ALIVE tick: by the time info.dead is true
    -- the haul is already on the ground, so this is the only in-brain view of
    -- what the tank was carrying. The engine's own count rides on the kill
    -- event (evt_carry) and is preferred when the event landed.
    rec.alive_carry  = info.carried_pills or 0
  end
end

function M.death_log_should_report(rec)
  return rec.alive_tick ~= nil
end

-- A death closes the life: the next DEATH line needs a new alive tick.
function M.death_log_reported(rec)
  rec.reported   = true
  rec.alive_tick = nil
end

function M.in_map(mx, my)
  return mx >= 0 and mx <= 255 and my >= 0 and my <= 255
end

-- -------------------------------------------------------------------------
-- STAY_AREA (constants.lua): the bot keeps every goal target and every
-- planned route inside a set of map-square rectangles. C.STAY_AREA is the
-- string "x1:y1:x2:y2[/x1:y1:x2:y2...]" (inclusive). Empty = off (keel).
-- The parse is cached on the string, so a cfg change takes effect at once.
-- -------------------------------------------------------------------------
local _stay = { src = nil, rects = nil, ring = nil }

local function _stay_parse()
  local s = C.STAY_AREA
  if s == _stay.src then return _stay.rects end
  _stay.src, _stay.rects, _stay.ring = s, nil, nil
  if type(s) ~= "string" or s == "" then return nil end
  local rects = {}
  for part in string.gmatch(s, "[^/]+") do
    local a, b, c, d = string.match(part, "^%s*(%d+):(%d+):(%d+):(%d+)%s*$")
    if a then
      a, b, c, d = tonumber(a), tonumber(b), tonumber(c), tonumber(d)
      rects[#rects + 1] = { math.min(a, c), math.min(b, d),
                            math.max(a, c), math.max(b, d) }
    end
  end
  if #rects == 0 then return nil end
  _stay.rects = rects
  return rects
end

-- The STAY_AREA rectangles { {x1, y1, x2, y2}, ... } (inclusive), or nil
-- when none is set. For gh_pt2_old.c (inp.c_std); do not change them.
function M.stay_rects()
  return _stay_parse()
end

-- True when a STAY_AREA is set.
function M.stay_on()
  return _stay_parse() ~= nil
end

-- True when (mx,my) is inside the STAY_AREA, or when no STAY_AREA is set.
-- A nil square counts as inside (nothing to test).
function M.stay_in(mx, my)
  local rects = _stay_parse()
  if not rects or not mx or not my then return true end
  for i = 1, #rects do
    local r = rects[i]
    if mx >= r[1] and mx <= r[3] and my >= r[2] and my <= r[4] then return true end
  end
  return false
end

-- Squares outside the STAY_AREA that touch it (8-neighbour): the fence the
-- bot's own path planner treats as impassable. Array of {mx, my}; nil = off.
function M.stay_ring()
  local rects = _stay_parse()
  if not rects then return nil end
  if _stay.ring then return _stay.ring end
  local ring, seen = {}, {}
  for i = 1, #rects do
    local r = rects[i]
    for x = r[1] - 1, r[3] + 1 do
      for y = r[2] - 1, r[4] + 1 do
        if (x < r[1] or x > r[3] or y < r[2] or y > r[4])
           and M.in_map(x, y) and not M.stay_in(x, y) then
          local k = y * 256 + x
          if not seen[k] then
            seen[k] = true
            ring[#ring + 1] = { x, y }
          end
        end
      end
    end
  end
  _stay.ring = ring
  return ring
end

-- The STAY_AREA square nearest to (mx,my); (mx,my) itself when inside or
-- when no STAY_AREA is set.
function M.stay_clamp(mx, my)
  local rects = _stay_parse()
  if not rects or M.stay_in(mx, my) then return mx, my end
  local bx, by, bd = mx, my, math.huge
  for i = 1, #rects do
    local r = rects[i]
    local cx = math.max(r[1], math.min(r[3], mx))
    local cy = math.max(r[2], math.min(r[4], my))
    local d = (cx - mx) * (cx - mx) + (cy - my) * (cy - my)
    if d < bd then bx, by, bd = cx, cy, d end
  end
  return bx, by
end

function M.mkey(mx, my)
  if my == nil or mx == nil then
    error(string.format("mkey: nil argument (mx=%s, my=%s)\n%s",
          tostring(mx), tostring(my), debug.traceback()), 2)
  end
  return my * C.MAP_W + mx
end
function M.mkey_x(k)     return k % C.MAP_W       end
function M.mkey_y(k)     return __idiv(k, C.MAP_W)      end

-- Set a tile-block (retry/no-build) cooldown WITH a debug breadcrumb, so
-- "why is (x,y) blocked for Nt?" is one grep in print2_bot*.log instead of
-- guessing from the duration. `src` is a short tag naming the call site/reason.
-- The print2 line is stripped from opt/, so production is just the table write.
function M.set_blocked(state, key, until_tick, src)
  state.blocked = state.blocked or {}
  state.blocked[key] = until_tick
  print2(string.format("BLOCK set (%d,%d) until=%d (+%dt) src=%s", key % C.MAP_W, __idiv(key, C.MAP_W), until_tick, until_tick - (state.tick or 0), tostring(src)))
end

-- ── Goal-shape blacklist ──
-- Written by init.lua's tick-budget kill catch-all, read by goal selection in
-- goals.lua. Lives here so both sides build the key identically: a goal whose
-- shape budget-killed the think THINK_KILL_TRIES ticks running is held off the
-- pool, otherwise pick_goal re-selects the exact shape that was killing us and
-- the bot livelocks (kills unwind the whole think, so nothing ever completes).
-- Keyed on (kind, target): target_id when the goal has one, else its tile.
function M.goal_blacklist_key(kind, target_id, mx, my)
  if kind == nil then return nil end
  if target_id ~= nil then return kind .. ":#" .. tostring(target_id) end
  return kind .. ":" .. tostring(mx or 0) .. "," .. tostring(my or 0)
end

-- Add a (kind,target) pair, purging expired entries on the way through — the
-- map only grows on budget kills, so this is the natural (and cheap) place.
function M.goal_blacklist_add(state, kind, target_id, mx, my, until_tick)
  local key = M.goal_blacklist_key(kind, target_id, mx, my)
  if not key then return nil end
  local bl = state._goal_blacklist
  if bl then
    local now = state.tick or 0
    for k, exp in pairs(bl) do
      if exp <= now then bl[k] = nil end
    end
  else
    bl = {}
    state._goal_blacklist = bl
  end
  bl[key] = until_tick
  return key
end

function M.goal_blacklisted(state, goal, now)
  local bl = state and state._goal_blacklist
  if not bl or not goal then return false end
  local key = M.goal_blacklist_key(goal.kind, goal.target_id, goal.mx, goal.my)
  if not key then return false end
  local exp = bl[key]
  if not exp then return false end
  if exp > (now or state.tick or 0) then return true end
  bl[key] = nil
  return false
end

function M.mdist(mx1, my1, mx2, my2)
  return math.abs(mx1 - mx2) + math.abs(my1 - my2)
end

-- True straight-line tile distance. Ranges that model a physical reach --
-- a pillbox's 8 tiles, gun range, the odds rings -- must use this, not mdist:
-- Manhattan calls a diagonal neighbour distance 2, so a mdist <= 8 test
-- silently excludes a band of tiles the pill can actually shoot.
function M.edist(mx1, my1, mx2, my2)
  local dx, dy = mx1 - mx2, my1 - my2
  return math.sqrt(dx * dx + dy * dy)
end

-- Range distance for C.RANGE_EUCLID (2026-12-11): straight-line distance
-- with the knob on, the old Manhattan distance with it off. Use it for
-- every range cut, search radius, score distance or travel estimate.
-- Keep mdist for neighbour tests (<= 1, == 1) and 4-way square walks.
function M.rdist(mx1, my1, mx2, my2)
  if C.RANGE_EUCLID then return M.edist(mx1, my1, mx2, my2) end
  return M.mdist(mx1, my1, mx2, my2)
end

-- Builder walk limits: the builder leashes (builder_pool) and
-- PLACE_DISPATCH_MAX_DIST (the long send). The engine's builder walks a
-- straight line, so with C.BUILDER_LEASH_EUCLID (default true) every one of
-- them measures straight-line distance. false = the old Manhattan measure.
function M.leash_dist(mx1, my1, mx2, my2)
  if C.BUILDER_LEASH_EUCLID then return M.edist(mx1, my1, mx2, my2) end
  return M.mdist(mx1, my1, mx2, my2)
end

-- A builder walk distance for a log or panel line: one decimal when it is
-- not a whole number (straight line), the old integer text when it is.
function M.fmt_ld(d)
  if d == nil then return "-" end
  if d == math.floor(d) then return string.format("%d", d) end
  return string.format("%.1f", d)
end

-- Half width of row dy of the tiles within builder reach r of a centre
-- (|dx| <= this): the circle with BUILDER_LEASH_EUCLID, else the diamond.
function M.leash_row_w(r, dy)
  if C.BUILDER_LEASH_EUCLID then
    local q = r * r - dy * dy
    if q < 0 then return -1 end
    return math.floor(math.sqrt(q) + 1e-9)
  end
  return r - math.abs(dy)
end

-- Chebyshev: diagonal neighbours are distance 1. "Beside" in the sense the
-- pill-spacing rule means -- the 8 tiles touching a pill are all distance 1.
function M.cdist(mx1, my1, mx2, my2)
  local dx, dy = math.abs(mx1 - mx2), math.abs(my1 - my2)
  return (dx > dy) and dx or dy
end

-- Chebyshev-style heuristic for 8-connected A*: consistent with diagonal moves
-- costing 1.41x a cardinal move. Returns an admissible estimate.
function M.hdist(mx1, my1, mx2, my2)
  local dx = math.abs(mx1 - mx2)
  local dy = math.abs(my1 - my2)
  return (dx + dy) + (1.41 - 2) * math.min(dx, dy)
end

function M.wdist(x1, y1, x2, y2)
  local dx, dy = x1 - x2, y1 - y2
  return math.floor(math.sqrt(dx * dx + dy * dy))
end

function M.mclamp(v)
  return v < 0 and 0 or (v > 255 and 255 or v)
end

-- Bolo-angle trig: 0=N, 64=E, 128=S, 192=W (0-255 wrapping)
-- Returns integer in [-128, +128]
function M.bsin(a)
  a = bit.band(a, 0xFF)
  return math.floor(math.sin(a * C.TWO_PI / 256) * 128 + 0.5)
end

function M.bcos(a)
  a = bit.band(a, 0xFF)
  return math.floor(math.cos(a * C.TWO_PI / 256) * 128 + 0.5)
end

-- Float-precision bolo-angle trig (no rounding, for smooth visuals and aiming)
function M.bsin_f(a)
  return math.sin(a * C.TWO_PI / 256)
end

function M.bcos_f(a)
  return math.cos(a * C.TWO_PI / 256)
end

-- Compute crosshair position: (x,y) in tile coords at gun_range from tank
function M.crosshair_at(tankx, tanky, direction, gun_range)
  local twx = tankx / 256.0
  local twy = tanky / 256.0
  local rad = direction * C.TWO_PI / 256
  return twx + math.sin(rad) * gun_range,
         twy - math.cos(rad) * gun_range
end

-- Float-precision aim_at: returns exact bolo angle (float, not rounded)
function M.aim_at_f(sx, sy, tx, ty)
  return math.atan(tx - sx, -(ty - sy)) * 256 / C.TWO_PI
end

-- Bolo angle from (sx,sy) toward (tx,ty)
function M.aim_at(sx, sy, tx, ty)
  return bit.band(math.floor(math.atan(tx - sx, -(ty - sy)) * 256 / C.TWO_PI + 0.5), 0xFF)
end

-- Signed angular difference a->b in [-128, +127]
-- Positive = b is clockwise of a
function M.adiff(a, b)
  local d = (b - a) % 256
  return d >= 128 and d - 256 or d
end

-- The gun heading every aim check compares against (C.AIM_FLOAT_ANGLE).
-- Knob on: info.tank_angle, the exact float the engine fires shells at
-- (falls back to info.direction when absent). Knob off: info.direction,
-- the engine angle floored to a byte (the old behaviour). The result can
-- be a float: do not pass it to bit ops (bit.band rounds 255.5 to 0).
function M.gun_angle(info)
  if C.AIM_FLOAT_ANGLE then return info.tank_angle or info.direction end
  return info.direction
end

-- Per-think stamps on the engine's info table, then note_shell_rules.
-- Brain.think calls this once at its top (in place of note_shell_rules) so
-- think's own aim checks can read info.gun_angle (= U.gun_angle(info)) as a
-- plain field: think() sits a few bytecodes under LuaJIT's jump limit
-- ("function too long for return fixup"), and a call per site does not fit.
function M.note_info(world, info)
  info.gun_angle = M.gun_angle(info)
  M.note_base_give_rules(info)   -- usable base stock (C.REFUEL_BASE_USABLE_STOCK)
  return M.note_shell_rules(world, info)
end

function M.is_water(tt)
  return tt == C.T_RIVER or tt == C.T_DEEPSEA
end

-- Aim-correction → key bits. For a correction (signed brads, +ve = need
-- to turn right), returns (hold_bit, tap_bit) suitable for OR'ing onto
-- the keys / taps masks. hold_thr is the magnitude above which we hold
-- the turn key continuously; tap_thr is where we switch to a single tap;
-- below tap_thr both bits are 0. Centralises a 4-line if-elseif-elseif-
-- elseif pattern that appeared in 8+ sites in steering.lua.
function M.aim_turn_bits(corr, hold_thr, tap_thr)
  if     corr >  hold_thr then return KEY_TURNRIGHT, 0
  elseif corr < -hold_thr then return KEY_TURNLEFT,  0
  elseif corr >  tap_thr  then return 0,             KEY_TURNRIGHT
  elseif corr < -tap_thr  then return 0,             KEY_TURNLEFT
  end
  return 0, 0
end

-- True if every intermediate tile between (x0,y0) and (x1,y1) is water.
-- Lets a boat-shell traveling over the corridor reach (x1,y1) without
-- being absorbed mid-flight by terrain. Hoisted from attack.lua and
-- steering.lua where it was duplicated verbatim.
function M.water_corridor_to(x0, y0, x1, y1)
  local blocked = M.bresenham(x0, y0, x1, y1, function(cx, cy)
    if not M.is_water(M.ttype(cx, cy)) then return true end
  end)
  return not blocked
end

-- Walk a Bresenham line from (x0,y0) to (x1,y1), calling fn(cx,cy) for each
-- intermediate tile (excluding start and end points).
-- If fn returns a non-nil, non-false value, stops early and returns that value.
-- Returns nil if the walk completes without early stop.
function M.bresenham(x0, y0, x1, y1, fn)
  local dx = math.abs(x1 - x0)
  local dy = math.abs(y1 - y0)
  local sx = x0 < x1 and 1 or -1
  local sy = y0 < y1 and 1 or -1
  local err = dx - dy
  local cx, cy = x0, y0
  while true do
    if cx == x1 and cy == y1 then break end
    local e2 = 2 * err
    if e2 > -dy then err = err - dy; cx = cx + sx end
    if e2 <  dx then err = err + dx; cy = cy + sy end
    if cx == x1 and cy == y1 then break end
    local result = fn(cx, cy)
    if result then return result end
  end
  return nil
end

-- Walk a precise float-coordinate line from (fx0,fy0) to (fx1,fy1), stepping
-- 0.5 units at a time, calling fn(tile_x, tile_y) for each unique tile visited.
-- This is symmetric (no Bresenham bias) and useful for LOS / cover checks
-- where rounding artifacts cause asymmetric results.
-- If fn returns a non-nil, non-false value, stops early and returns that value.
--
-- Optional `viz_color` = {r, g, b, a} draws an overlay_rect on each
-- visited tile via viz.rect. When viz_color is set, viz_id MUST also
-- be supplied (the V-dialog checkbox the rect is gated by); calling
-- with viz_color and no viz_id raises a Lua error from viz.rect.
-- Every tile the segment (fx0,fy0)-(fx1,fy1) touches, in order (grid
-- traversal, Amanatides-Woo). line_walk samples every 0.5 tile and can skip a
-- tile the line only clips at a corner; this one cannot. A line through an
-- exact tile corner visits both side tiles. fn(mx, my) returning a truthy
-- value stops the walk and that value is returned.
function M.line_walk_tiles(fx0, fy0, fx1, fy1, fn)
  local mx, my = math.floor(fx0), math.floor(fy0)
  local ex, ey = math.floor(fx1), math.floor(fy1)
  local dx, dy = fx1 - fx0, fy1 - fy0
  local sx = dx > 0 and 1 or (dx < 0 and -1 or 0)
  local sy = dy > 0 and 1 or (dy < 0 and -1 or 0)
  local tdx = sx ~= 0 and math.abs(1 / dx) or math.huge
  local tdy = sy ~= 0 and math.abs(1 / dy) or math.huge
  local tmx = sx > 0 and (mx + 1 - fx0) * tdx or (sx < 0 and (fx0 - mx) * tdx or math.huge)
  local tmy = sy > 0 and (my + 1 - fy0) * tdy or (sy < 0 and (fy0 - my) * tdy or math.huge)
  local r = fn(mx, my)
  if r then return r end
  local n = math.abs(ex - mx) + math.abs(ey - my)
  for _ = 1, n + 2 do
    if mx == ex and my == ey then return nil end
    if math.abs(tmx - tmy) < 1e-9 then
      -- Exact corner: visit both side tiles, then the diagonal one.
      r = fn(mx + sx, my); if r then return r end
      r = fn(mx, my + sy); if r then return r end
      mx, my = mx + sx, my + sy
      tmx, tmy = tmx + tdx, tmy + tdy
    elseif tmx < tmy then
      mx = mx + sx; tmx = tmx + tdx
    else
      my = my + sy; tmy = tmy + tdy
    end
    if tmx > 1 + 1e-9 and tmy > 1 + 1e-9 and not (mx == ex and my == ey) then
      -- Float drift past the end: stop on the end tile.
      mx, my = ex, ey
    end
    r = fn(mx, my); if r then return r end
  end
  return nil
end

function M.line_walk(fx0, fy0, fx1, fy1, fn, viz_color, viz_id)
  local ddx = fx1 - fx0
  local ddy = fy1 - fy0
  local dlen = math.sqrt(ddx * ddx + ddy * ddy)
  if dlen < 0.01 then return nil end
  local steps = math.ceil(dlen * 2)  -- 2 samples per tile = 0.5-unit steps
  local stepx, stepy = ddx / steps, ddy / steps
  local visited = {}
  for i = 0, steps do
    local fx = fx0 + stepx * i
    local fy = fy0 + stepy * i
    local bx = math.floor(fx)
    local by = math.floor(fy)
    local k = by * 256 + bx
    if not visited[k] then
      visited[k] = true
      if BRAIN_DEBUG_MODE and viz_color then
        local r, g, b, a = viz_color[1], viz_color[2], viz_color[3], viz_color[4] or 200
        -- Draw two nested outlines for thickness
        viz.rect(viz_id, bx,         by,         bx + 1,    by + 1,    r, g, b, a)
        viz.rect(viz_id, bx + 0.05,  by + 0.05,  bx + 0.95, by + 0.95, r, g, b, a)
      end
      local result = fn(bx, by)
      if result then return result end
    end
  end
  return nil
end

-- =========================================================================
-- nav_turn_speed — shared turn + proportional speed control
--
-- Replaces the repeated pattern of:
--   if corr > 10  → hold turn   elseif corr > 2  → tap turn
--   if abs_corr < 32 → accel    elseif abs_corr > 64 → brake
--
-- The old 32°/64° thresholds left a dead band where the tank coasted,
-- causing overshoots at A* waypoint turns.  This version ramps speed
-- proportionally: full speed when well-aimed, smooth deceleration as
-- the turn angle increases, hard brake when facing away.
--
-- max_speed: terrain-dependent cap (default 48).  Callers in combat
--   rushes can pass a higher value.
-- min_speed: floor for braking (default 4).  ws_retreat passes lower.
-- =========================================================================
-- The turn speed cap's shape (steering.lua's turn cap, and the c-sim
-- copies of it: cworldsim.set_real_turn, danger.lua bod_fill). Past START
-- bradians of heading error the top speed falls from the base cap to FLOOR
-- (speed units of info.speed) over RAMP more bradians. RAMP is the same
-- number as WSIM_TURN_CAP_RAMP in src/bolo/internal/brain_worldsim.h.
M.TURN_CAP_START = 10
M.TURN_CAP_RAMP  = 70
M.TURN_CAP_FLOOR = 6
-- nav_turn_cap(nav_cap, turn_cap) — the speed a corner is taken at.
-- nav_cap is a top-speed cap (C.NAV_TOP_SPEED / C.NAV_CRUISE_SPEED) and
-- turn_cap its turn-radius twin (C.NAV_TURN_*). Normally the lower of the
-- two, so a slow turn rate lowers the cap. With C.STEER_TURN_SPEEDUP a turn
-- rate faster than our top speed raises it by the same ratio, at most
-- x C.STEER_TURN_SPEEDUP_MAX and never above our live top speed
-- (C.NAV_TOP_SPEED). Under classic rules this is math.min(nav_cap, turn_cap).
function M.nav_turn_cap(nav_cap, turn_cap)
  local r = LP.turn_speedup()
  if r then
    local up = C.STEER_TURN_SPEEDUP_MAX
    if type(up) ~= "number" or up < 1 then up = 1 end
    if r < up then up = r end
    local v = nav_cap * up
    if v > C.NAV_TOP_SPEED then v = C.NAV_TOP_SPEED end
    if v < nav_cap then v = nav_cap end
    return v
  end
  return math.min(nav_cap, turn_cap)
end

-- enemy_speed_scale() — nil, or the factor enemy terrain speed caps
-- (C.MAP_SPEED) take under C.ENEMY_SPEED_OWN_MODS (our speed modifier).
function M.enemy_speed_scale()
  return LP.enemy_speed_scale()
end

--- Whether a wall is worth shells under C.WALL_SHOOT_LIFE_MAX: always when
--- the knob is 0 (the old behaviour), otherwise only when the live
--- building_life (info.rules; classic 4 when the host does not send it) is
--- at most the knob. Joust walls take 255 hits and are never shot.
function M.wall_shootable(info)
  local cap = C.WALL_SHOOT_LIFE_MAX or 0
  if cap <= 0 then return true end
  local r = info and info.rules
  local life = r and r.building_life
  if type(life) ~= "number" or life <= 0 then life = 4 end
  return life <= cap
end

function M.nav_turn_speed(corr, speed, max_speed, min_speed)
  local keys, taps = 0, 0
  local abs_corr = math.abs(corr)
  max_speed = max_speed or C.NAV_CRUISE_SPEED   -- 48 classic
  min_speed = min_speed or 4

  -- Turning: 3-tier hold/tap/none
  if     corr >  10 then keys = bit.bor(keys, KEY_TURNRIGHT)
  elseif corr < -10 then keys = bit.bor(keys, KEY_TURNLEFT)
  elseif corr >   2 then taps = bit.bor(taps, KEY_TURNRIGHT)
  elseif corr <  -2 then taps = bit.bor(taps, KEY_TURNLEFT)
  end

  -- Speed: proportional to aim quality
  --   < 16°  : accelerate up to max_speed (was: full throttle ignoring cap)
  --   16-80° : linear ramp from max_speed down to min_speed
  --   > 80°  : hard brake
  if abs_corr < 16 then
    -- Honor max_speed even when well-aimed. Without this, callers that
    -- want a slow creep (e.g. centering on a tile) get the engine's
    -- default ~48 wu/tick instead of their requested cap.
    if speed > max_speed + 1 then
      keys = bit.bor(keys, KEY_SLOWER)
    elseif speed < max_speed then
      keys = bit.bor(keys, KEY_FASTER)
    end
  elseif abs_corr > 80 then
    if speed > min_speed then keys = bit.bor(keys, KEY_SLOWER) end
  else
    -- The ramp sets the speed a turn is taken at, so the nav caps give way to
    -- the turn-radius caps when our turn rate is slower than our top speed
    -- (live_physics.lua scales both; under classic rules they are equal).
    local ramp_max = max_speed
    if max_speed == C.NAV_CRUISE_SPEED then
      ramp_max = M.nav_turn_cap(max_speed, C.NAV_TURN_CRUISE_SPEED)
    elseif max_speed == C.NAV_TOP_SPEED then
      ramp_max = M.nav_turn_cap(max_speed, C.NAV_TURN_TOP_SPEED)
    end
    local factor = 1.0 - (abs_corr - 16) / 64.0
    local desired = math.max(min_speed, math.floor(factor * ramp_max))
    if speed > desired + 4 then
      keys = bit.bor(keys, KEY_SLOWER)
    elseif speed < desired then
      keys = bit.bor(keys, KEY_FASTER)
    end
  end

  return keys, taps
end

-- =========================================================================
-- Shells and bases: does a base on the shell line stop the shell?
--
-- The engine rule (src/bolo/shells.c, the base check in the shell update, and
-- src/bolo/bases.c basesCanHit):
--   * a shell fired by a tank ON A BOAT stops at ANY base;
--   * otherwise it stops at a base only when basesCanHit is true: the base
--     owner is not allied to the shooter, the base is not neutral, and the
--     base armour is above rules.base_hit_armour;
--   * a pill shell has owner NEUTRAL (pillbox.c), so basesCanHit is always
--     false and no base ever stops it.
-- So a tank on land shoots over its own bases, allied bases, neutral bases and
-- hostile bases at or below base_hit_armour. Every shell-line check in this
-- brain asks THESE functions, so the copies cannot disagree again.
--
-- What the player can see: the base owner ("friendly" = ours or an ally's,
-- "neutral", "hostile") and, for a hostile base, only 1 or 0 in base.health
-- (bases.c basesGetBrainBaseInRect: 1 = armour above base_capture_armour,
-- 0 = at or below it). The real armour of a hostile base is not known, so a
-- hostile base blocks unless that bit PROVES armour <= base_hit_armour, which
-- is only when health is 0 and base_hit_armour >= base_capture_armour.
-- An owner the brain does not know also blocks (the old answer).
-- =========================================================================
local CLASSIC_BASE_HIT_ARMOUR     = 4   -- sim_rules.c: BASE_MIN_CAN_HIT
local CLASSIC_BASE_CAPTURE_ARMOUR = 9
M.CLASSIC_BASE_HIT_ARMOUR     = CLASSIC_BASE_HIT_ARMOUR
M.CLASSIC_BASE_CAPTURE_ARMOUR = CLASSIC_BASE_CAPTURE_ARMOUR

--- Save this think's shell rules on the world: base_hit_armour and
--- base_capture_armour from info.rules (classic 4 / 9 when the host does
--- not send them), and whether our tank is on a boat (info.inboat).
--- Brain.think calls it once per think; every helper below reads it, and
--- falls back to classic rules on land when it was never called (tests).
function M.note_shell_rules(world, info)
  if not world then return end
  local sr = world._shell_rules
  if not sr then sr = {}; world._shell_rules = sr end
  local r = info and info.rules
  local hit = r and r.base_hit_armour
  if type(hit) ~= "number" then hit = CLASSIC_BASE_HIT_ARMOUR end
  local cap = r and r.base_capture_armour
  if type(cap) ~= "number" or cap <= 0 then cap = CLASSIC_BASE_CAPTURE_ARMOUR end
  sr.hit    = hit
  sr.cap    = cap
  sr.inboat = (info and info.inboat) and true or false
end

--- Is a tank shell fired from tile (omx, omy) a shot from a boat?
--- Deep sea or a boat tile: yes (a tank there is on a boat). River: only
--- when our tank is on a boat now (it keeps the boat on the river). Any
--- land tile: no (a tank leaves its boat when it drives onto land).
function M.tank_shell_on_boat(world, omx, omy)
  if omx == nil or omy == nil then
    local sr = world and world._shell_rules
    return (sr and sr.inboat) or false
  end
  local tt = M.ttype_peek(omx, omy)
  if tt == C.T_DEEPSEA or tt == C.T_BOAT then return true end
  if tt == C.T_RIVER then
    local sr = world and world._shell_rules
    return (sr and sr.inboat) or false
  end
  return false
end

--- Does `base` (a world.bases entry) stop a shell from OUR tank?
--- on_boat: the shot is fired from a boat (see tank_shell_on_boat).
function M.base_stops_tank_shell(world, base, on_boat)
  if not base then return false end
  if on_boat then return true end
  local owner = base.owner
  if owner == "friendly" or owner == "allied" or owner == "neutral" then
    return false
  end
  if owner ~= "hostile" then return true end
  local sr = world and world._shell_rules
  local hit = (sr and sr.hit) or CLASSIC_BASE_HIT_ARMOUR
  local cap = (sr and sr.cap) or CLASSIC_BASE_CAPTURE_ARMOUR
  if (base.health or 1) <= 0 and hit >= cap then return false end
  return true
end

--- Does the base on tile (mx, my), if any, stop a shell our tank fires from
--- tile (omx, omy)? False when no base stands on (mx, my).
function M.base_tile_stops_tank_shell(world, mx, my, omx, omy)
  local ba = world and world.base_at
  local e = ba and ba[my * 256 + mx]
  local b = e and e.base
  if not b then return false end
  return M.base_stops_tank_shell(world, b, M.tank_shell_on_boat(world, omx, omy))
end

--- Does the world.pill_at entry e on square (mx, my) stop a tank shell?
--- C.SHOT_PATH_SKIP_DEAD_PILLS on: only a live pill on that square (health
--- > 0, not in a tank), checked against the live table world.pills[e.id].
--- That is the engine rule (pillbox.c pillsHitSlot): a dead pill lets the
--- shell pass, a live pill of ANY owner (ours too) stops it.
--- Knob off: every entry with a pill stops it (the old rule).
function M.pill_entry_stops_shell(world, e, mx, my)
  if not C.SHOT_PATH_SKIP_DEAD_PILLS then return e.pill ~= nil end
  local p = (e.id and world.pills and world.pills[e.id]) or e.pill
  if not p or p.in_tank or (p.health or 0) <= 0 then return false end
  if p.mx ~= nil and (p.mx ~= mx or p.my ~= my) then return false end
  return true
end

--- A pill shell: no base ever stops it (owner NEUTRAL, see above).
function M.base_stops_pill_shell()
  return false
end

--- Mark each base for the C attack sweep (gh_attack.c aim_line_trees):
--- base._shell_pass_land = true when a shell from our tank ON LAND flies over
--- it. The C reads this flag and applies the boat rule itself, so the rule
--- above stays the only copy. A base without the flag blocks (the old answer).
function M.mark_base_shell_pass(world)
  local ba = world and world.base_at
  if not ba then return end
  for _, e in pairs(ba) do
    local b = e.base
    if b then b._shell_pass_land = not M.base_stops_tank_shell(world, b, false) end
  end
end

-- =========================================================================
-- is_placeable — can a pillbox be placed at (mx, my)?
-- Checks terrain type and ensures no existing pill or base occupies it.
-- =========================================================================
function M.is_placeable(mx, my, world)
  local tt = M.ttype(mx, my)
  if not (tt == C.T_GRASS or tt == C.T_ROAD or tt == C.T_RUBBLE
          or tt == C.T_SWAMP or tt == C.T_CRATER or tt == C.T_FOREST) then
    return false
  end
  local k = my * C.MAP_W + mx
  if world.pill_at[k] then return false end
  if world.base_at[k] then return false end
  return true
end

-- is_placeable_peek: the same answer, but the terrain read goes through
-- ttype_peek, so it does not record the tile in the terrain change list.
-- For read-only planners (focus_vote.lua): a plan that reads tiles the bot
-- would not read otherwise must not change which terrain changes it sees.
function M.is_placeable_peek(mx, my, world)
  local tt = M.ttype_peek(mx, my)
  if not (tt == C.T_GRASS or tt == C.T_ROAD or tt == C.T_RUBBLE
          or tt == C.T_SWAMP or tt == C.T_CRATER or tt == C.T_FOREST) then
    return false
  end
  local k = my * C.MAP_W + mx
  if world.pill_at[k] then return false end
  if world.base_at[k] then return false end
  return true
end

-- =========================================================================
-- los_coverage — count clear LOS tiles from (mx, my) by sampling directions.
-- Traces rays outward; stops at walls, forests, and map edges.
-- Returns total count of clear tiles across all rays.
-- =========================================================================
function M.los_coverage(mx, my, num_dirs, max_range)
  num_dirs  = num_dirs  or 8
  max_range = max_range or 8
  local total = 0
  for i = 0, num_dirs - 1 do
    local angle = i * C.TWO_PI / num_dirs
    local dx = math.cos(angle)
    local dy = math.sin(angle)
    for r = 1, max_range do
      local cx = math.floor(mx + dx * r + 0.5)
      local cy = math.floor(my + dy * r + 0.5)
      if not M.in_map(cx, cy) then break end
      local tt = M.ttype(cx, cy)
      if tt == C.T_BUILDING or tt == C.T_HALFBUILD then break end
      total = total + 1
    end
  end
  return total
end

-- How many HUMAN players are on our team right now.
--
-- Both inputs are engine-authoritative, so this needs no broadcast heuristic
-- and has no join-lag window:
--   * info.allies      — the alliance bitmap over IN-USE slots. It INCLUDES
--                        our own bit (players.c playersGetAlliesBitMap sets
--                        the bit when count == playerNum).
--   * info.player_bots — per-slot PLAYER_FLAG_BOT bitmap. The flag is
--                        server-set at bot creation (server_sim.c stamps it
--                        BEFORE the join is published, so it arrives with the
--                        player), is documented "server-set, trusted — never
--                        honour from a client packet" (player_flags.h), and is
--                        deliberately kept OUT of client_snapshot.c's
--                        snapshotMask so it survives every snapshot tick
--                        instead of being clobbered to 0 by out-of-view stubs.
-- So allied humans = allies & ~player_bots — the same idiom init.lua already
-- uses to address the human-only chat path.
--
-- Our own bit is cleared FIRST. A brain always carries the BOT flag, so the
-- mask would drop us anyway; but if it ever failed to (a brain driven in a slot
-- the server never flagged), we would classify OURSELVES as a human ally, and
-- every human-ally-gated behaviour would silently flip for a lone bot. Being
-- explicit costs one operation.
function M.human_ally_count(info)
  if not info then return 0 end
  local allies = info.allies or 0
  local me     = info.player_number
  if me then allies = bit.band(allies, bit.bnot(bit.lshift(1, me))) end
  local mask   = bit.band(allies, bit.bnot(info.player_bots or 0))
  local n = 0
  while mask ~= 0 do
    if bit.band(mask, 1) ~= 0 then n = n + 1 end
    mask = bit.rshift(mask, 1)
  end
  return n
end

-- C.REPOS_HUMAN_PLACED_HOLD_TICKS: true while pill record p was placed by a
-- human team-mate less than that many ticks ago (world.lua stamps placed_tick
-- and placed_by). The bots leave such a pill where the human put it. Second
-- result: its age in ticks.
function M.repos_human_hold(info, p, now)
  local lim = C.REPOS_HUMAN_PLACED_HOLD_TICKS or 0
  local pn  = p and p.placed_by
  if lim <= 0 or not pn or not p.placed_tick or not info then return false end
  if pn < 0 or pn > 31 or pn == info.player_number then return false end
  local b = bit.lshift(1, pn)
  if bit.band(info.allies or 0, b) == 0
     or bit.band(info.player_bots or 0, b) ~= 0 then return false end
  local age = (now or 0) - p.placed_tick
  return age < lim, age
end

-- THE HUMAN-ALLY GATE for the factors that exist only to help a human
-- team-mate (REPAIR_BOOST, REPAIR_SMALL_TOPUP, DEFEND_BOOST; Andrew Nov 19:
-- "all these are just for bots that are allies to humans"). true when the
-- team has at least one human ally, or when the test-only knob
-- HUMAN_ALLY_BOOST_TEST_FORCE is on (bot-only bench games). A bot-only game
-- reads false, so its behaviour does not change.
function M.human_ally_boost(info)
  if C.HUMAN_ALLY_BOOST_TEST_FORCE then return true end
  return M.human_ally_count(info) >= 1
end

-- IS A HUMAN TEAM-MATE STANDING CLOSE TO US?
--
-- M.human_ally_count above answers "are there humans on the team", which is a
-- lobby question. This answers "is one of them RIGHT HERE", which is a map
-- question, and the two have different sources: a count comes off the two
-- bitmaps, a distance has to come off the engine's object scan.
--
-- The join is ob.idnum: an allied tank object carries the owner's PLAYER
-- NUMBER, so the same player_bots bitmap that names the humans on the team
-- also names which of the visible allied tanks belongs to one. A tank we
-- cannot see is not near us as far as any behaviour is concerned, so an
-- invisible human is simply absent here — no ghosting, no last-known guess.
--
-- Distance is CHEBYSHEV (the larger of the two axes), the way a screen is
-- measured and the way every other "within N tiles of me" rule in this brain
-- reads. Returns the distance to the NEAREST such human, or nil for none,
-- and that human's player number as a second value.
-- `tiles` is a cap: a human further off than that is not reported at all.
-- `only` (optional) is a set {[pn]=true}: a human not in it is skipped
-- (orders.human_near_suicide passes the humans seen shooting at the pill).
function M.human_ally_near(info, mx, my, tiles, only)
  if not info or not mx or not tiles or tiles <= 0 then return nil end
  local allies = info.allies or 0
  local bots   = info.player_bots or 0
  local me     = info.player_number
  local OT     = _G.OBJECT_TANK
  local OH     = _G.OBJECT_HOSTILE or 0
  local best, best_pn
  for _, ob in ipairs(info.objects or {}) do
    local pn = ob.idnum or -1
    if ob.type == OT and pn >= 0 and pn ~= me
       and bit.band(ob.info or 0, OH) == 0
       and bit.band(allies, bit.lshift(1, pn)) ~= 0
       and bit.band(bots, bit.lshift(1, pn)) == 0
       and (not only or only[pn]) then
      local dx = math.abs(bit.rshift(ob.x or 0, 8) - mx)
      local dy = math.abs(bit.rshift(ob.y or 0, 8) - my)
      local d  = (dx > dy) and dx or dy
      if d <= tiles and (not best or d < best) then best, best_pn = d, pn end
    end
  end
  return best, best_pn
end

-- ── DIFFICULTY (Stage 3 Pass B) — deterministic aim/fire handicaps ─────────
-- Both helpers are exact no-ops at their default (0) argument: they return
-- BEFORE touching any float / hash / state, so Hard (all difficulty knobs 0)
-- stays bit-for-bit identical to today's brain. The ONLY source of variation
-- is the deterministic (tick-block + target + per-bot) hash below — never
-- math.random (the determinism recipe forbids a fresh draw on a per-tick
-- decision path).

-- AIM_ERROR_BRADS: rotate an aim POINT (tx,ty) about the tank by a signed brad
-- offset in [-err_brads, err_brads]. The offset is deterministic and changes
-- only every AIM_ERROR_PERIOD ticks, so it reads as "this bot's aim is a bit
-- off" rather than per-tick jitter. Seeded by (tick/period + target id +
-- per-bot replan_offset) so different bots, different targets and different
-- time-windows miss in different directions, all reproducibly. Callers apply
-- this to the point BEFORE the shell-path check reads it, so the validated
-- path is the deflected path (a deflected shell can never hit a friendly a
-- clear-check thought clear).
local AIM_ERROR_PERIOD = 40
function M.aim_error_point(state, err_brads, tankx, tanky, tx, ty, tid)
  if not err_brads or err_brads == 0 then return tx, ty end   -- no-op: nothing computed
  local nid = (type(tid) == "number") and tid or 0
  local blk = math.floor((state.tick or 0) / AIM_ERROR_PERIOD)
  -- seed < ~3000 => seed*2654435761 < 2^43, exact in a double; low 16 bits mixed
  local seed = blk + nid + (state.replan_offset or 0)
  local h    = (seed * 2654435761) % 65536
  local off  = (h % (2 * err_brads + 1)) - err_brads   -- integer in [-E, E]
  if off == 0 then return tx, ty end
  local ang = off * (math.pi * 2 / 256)
  local s, c = math.sin(ang), math.cos(ang)
  local dx, dy = tx - tankx, ty - tanky
  return tankx + dx * c - dy * s, tanky + dx * s + dy * c
end

-- LGM_MISS_WU / LGM_HIT_PCT: a man-only aim handicap. Shots at a man (the
-- kill_lgm aim point, both the fire gate and the crosshair search) aim at
-- him only LGM_HIT_PCT percent of the time; otherwise the aim POINT moves
-- LGM_MISS_WU world units from him, so the shell bursts near him (a man dies
-- inside 128 wu of a burst) and the tank still turns toward him and fires.
-- A walking man (vx, vy: his velocity) is missed BEHIND him, within 45
-- degrees either side: a late shot, which he walks away from. A man
-- standing still is missed in one of 16 directions. Drawn per
-- (LGM_MISS_PERIOD-think block + target id + per-bot replan_offset) with the
-- same hash as aim_error_point, so both call sites in one think move by the
-- same amount and a seed replays exactly. No math.random. No-op (nothing
-- computed) at miss_wu <= 0, the default.
local LGM_MISS_PERIOD = 12
function M.lgm_miss_point(state, miss_wu, hit_pct, tx, ty, tid, vx, vy)
  if not miss_wu or miss_wu <= 0 then return tx, ty end   -- no-op
  local nid = (type(tid) == "number") and tid or 0
  local blk = math.floor((state.tick or 0) / LGM_MISS_PERIOD)
  local seed = blk + nid * 7 + (state.replan_offset or 0)
  local h    = (seed * 2654435761) % 65536
  if (h % 100) < (hit_pct or 0) then return tx, ty end    -- this block aims true
  local k = math.floor(h / 4096)                           -- 0..15
  local ang
  vx, vy = vx or 0, vy or 0
  if vx * vx + vy * vy > 1 then
    -- behind him: the bearing of -v, plus -2..2 steps of 22.5 degrees
    ang = math.atan(-vx, vy) + ((k % 5) - 2) * (math.pi * 2 / 16)
  else
    ang = k * (math.pi * 2 / 16)
  end
  return tx + math.sin(ang) * miss_wu, ty - math.cos(ang) * miss_wu
end

-- FIRE_HOLD_TICKS: brain-side reload gate. Returns true when a shot must be
-- SUPPRESSED this tick (a recent shot is still inside the hold window); else
-- stamps state._last_fire_tick and returns false so the caller fires. No-op
-- (never suppresses, never stamps, never writes state) at hold_ticks <= 0.
-- Suppressing KEY_SHOOT keeps shot_tracker's in-flight kill-lock accounting
-- consistent: the tracker keys off the real info.shells decrement, so a shot
-- we never fire is a shell that never leaves and is never counted.
function M.fire_hold_block(state, hold_ticks)
  if not hold_ticks or hold_ticks <= 0 then return false end   -- no-op
  local now  = state.tick or 0
  local last = state._last_fire_tick
  if last and (now - last) < hold_ticks then return true end
  state._last_fire_tick = now
  return false
end

-- =========================================================================
-- REFUEL BASE RULES.  One set of rules for "is this base worth a refuel
-- trip", shared by the refuel goal (goals.lua nearest_resupply_base and
-- filter_refuel) and the order bid's refuel stop (orders.lua
-- nearest_friendly_base).  need_a / need_s say which resources the caller
-- needs; now is state.tick, the clock obs_tick is written with.
--
--   1. empty      the base was seen (obs_tick set, ANY age) holding 0 of
--                 every resource we need.  A stale "empty" observation is
--                 still more reliable than a trip to find out.
--   2. low_stock  a fresh observation (now > 0 and now - obs_tick <
--                 REFUEL_OBS_STALE) holds less than REFUEL_MIN_STOCK of
--                 every resource we need.
--   3. markup     a base that passes 1 and 2: cost x REFUEL_LOW_ARMOUR_MULT
--                 / x REFUEL_LOW_SHELLS_MULT for each resource we need that
--                 a fresh observation (now - obs_tick < REFUEL_OBS_STALE)
--                 has below REFUEL_MIN_STOCK.  See refuel_low_stock_mult in
--                 goals.lua for why.
--
-- UNITS.  b.obs_armour is RAW engine base armour (0..90), see
-- base_armour_steps below.  REFUEL_MIN_STOCK counts armour in steps of five
-- (the info.base.armour number), so these rules compare
-- base_armour_steps(b.obs_armour) against it.  Shells are raw on every path
-- and are compared as they are.
-- =========================================================================

-- BASE ARMOUR UNITS.  world.bases[id].obs_armour always holds RAW engine
-- base armour, 0..90 (bases.h BASE_FULL_ARMOUR), which is the number
-- EVENT_BASE_STOCK carries.  One tank refuel moves the same raw amount from
-- the base to the tank (bases.c basesRefueling), and the attack_base markup and
-- steal (goals.lua base_armour_obs) count shells against it.
-- info.base.armour is that number divided by five and rounded down (bases.c
-- basesGetBrainBaseItem: armour / 5, so a full 90 reads 18).
local BASE_ARMOUR_STEP = 5

-- Raw base armour -> the info.base.armour number (steps of five).
function M.base_armour_steps(raw)
  return math.floor((raw or 0) / BASE_ARMOUR_STEP)
end

-- The raw armour to store for an info.base.armour reading.  When the raw
-- number already stored (from EVENT_BASE_STOCK) rounds down to this same
-- reading, it is the exact value and is kept.  Else the reading times five,
-- the lowest raw armour that gives this reading.
function M.base_armour_raw_from_info(steps, prev_raw)
  steps = steps or 0
  if prev_raw and M.base_armour_steps(prev_raw) == steps then
    return prev_raw
  end
  return steps * BASE_ARMOUR_STEP
end

-- ---- USABLE BASE STOCK (C.REFUEL_BASE_USABLE_STOCK) ---------------------
-- A base does not hand out all it holds.  bases.c basesRefueling gives one
-- stock to a tank only while
--     base_stock - base_<stock>_give >= base_min_<stock>
-- and then moves at most base_<stock>_give of it.  Classic rules
-- (internal/bases.h): armour min 10, give 5; shells min 0, give 1.  So a
-- base holding 10-14 armour gives NO armour at all, and one holding 20
-- gives 10 (20 -> 15 -> 10, then 10 - 5 < 10 stops it).  Usable stock is
--     give * floor((raw - min) / give)   for raw >= min, else 0
-- (a full give each refuel; a tank a little short of full takes less, which
-- only leaves the base more).  Shells under classic rules: usable = raw.
--
-- Bug (2026-12-05, debug session 20261205_115959_4_shakedown_bcb, player 1,
-- brain tick 77439): HELM parked on its own base #15 holding 12-13 armour,
-- read it as 13 armour to give, gained nothing, and died at 0 armour to a
-- pill.  28 deaths over two Bob's Country Bunker games.
--
-- info.rules has no base_min_* / base_*_give today (braincore.c rule list);
-- when it does, note_base_give_rules reads them, else the classic numbers.
-- false = the old rule: every unit the base holds counts (raw stock).
local BASE_GIVE = { min_arm = 10, give_arm = 5, min_sh = 0, give_sh = 1 }
M._BASE_GIVE = BASE_GIVE   -- unit tests

function M.note_base_give_rules(info)
  local r = info and info.rules
  local function num(v, dflt, lo)
    if type(v) == "number" and v >= lo then return v end
    return dflt
  end
  BASE_GIVE.min_arm  = num(r and r.base_min_armour,  10, 0)
  BASE_GIVE.give_arm = num(r and r.base_armour_give,  5, 1)
  BASE_GIVE.min_sh   = num(r and r.base_min_shells,   0, 0)
  BASE_GIVE.give_sh  = num(r and r.base_shells_give,  1, 1)
end

local function usable_stock(raw, min, give)
  raw = raw or 0
  if raw - give < min then return 0 end
  return give * math.floor((raw - min) / give)
end

-- Raw base armour -> the raw armour the engine will hand out.  Knob off:
-- the raw number, as before.
function M.base_usable_armour(raw)
  if not C.REFUEL_BASE_USABLE_STOCK then return raw or 0 end
  return usable_stock(raw, BASE_GIVE.min_arm, BASE_GIVE.give_arm)
end

-- Raw base shells -> the shells the engine will hand out.
function M.base_usable_shells(raw)
  if not C.REFUEL_BASE_USABLE_STOCK then return raw or 0 end
  return usable_stock(raw, BASE_GIVE.min_sh, BASE_GIVE.give_sh)
end

-- info.base.armour (steps of five) -> usable armour in the same steps.
-- The steps are turned back to raw as steps * 5, the lowest raw for that
-- reading; under classic rules (min and give both multiples of five) every
-- raw with that reading has the same usable stock, so this is exact there.
function M.base_info_usable_armour_steps(steps)
  if not C.REFUEL_BASE_USABLE_STOCK then return steps or 0 end
  return M.base_armour_steps(M.base_usable_armour(M.base_armour_raw_from_info(steps)))
end

-- Usable armour of a world.bases entry, in steps of five (the unit
-- REFUEL_MIN_STOCK counts armour in).
local function obs_usable_arm_steps(b)
  return M.base_armour_steps(M.base_usable_armour(b.obs_armour))
end

-- Rule 1.  True when the base is seen holding 0 of everything we need.
function M.refuel_base_empty(b, need_a, need_s)
  if not b.obs_tick then return false end
  local has_a = obs_usable_arm_steps(b) > 0
  local has_s = M.base_usable_shells(b.obs_shells) > 0
  return not ((need_a and has_a) or (need_s and has_s))
end

-- Rule 2.  True when a fresh observation is below REFUEL_MIN_STOCK for
-- every resource we need.
function M.refuel_base_low_stock(b, need_a, need_s, now)
  if not (b.obs_tick and now > 0 and (now - b.obs_tick) < C.REFUEL_OBS_STALE) then
    return false
  end
  if need_a and obs_usable_arm_steps(b) >= C.REFUEL_MIN_STOCK then return false end
  if need_s and M.base_usable_shells(b.obs_shells) >= C.REFUEL_MIN_STOCK then return false end
  return true
end

-- Rule 2b (C.REFUEL_BASE_USABLE_STOCK).  True when we need armour, a fresh
-- observation shows the base can give none (usable armour 0, see
-- base_usable_armour), and it cannot give us shells we also need.  Rule 2
-- passes such a base whenever any one needed stock is high, so a base with
-- 13 armour and 70 shells won the refuel for a tank short of armour only
-- and the tank sat on it gaining nothing.  A base we need for shells too
-- still passes (it is scored on what it can give); one we need only for
-- shells is never rejected here.  need_a / need_s should be the refuel
-- reasons (below the armour / shell targets), not "below full".
function M.refuel_base_no_usable_armour(b, need_a, need_s, now)
  if not C.REFUEL_BASE_USABLE_STOCK or not need_a then return false end
  if not (b.obs_tick and now > 0 and (now - b.obs_tick) < C.REFUEL_OBS_STALE) then
    return false
  end
  if M.base_usable_armour(b.obs_armour) > 0 then return false end
  if need_s and M.base_usable_shells(b.obs_shells) > 0 then return false end
  return true
end

-- Rule 3.  Returns mult, detail.  detail carries the chip inputs for the
-- panels: fresh, low_arm, low_sh, need_arm, need_sh (need_* are set only
-- on a fresh observation), obs_sh, obs_arm (armour in steps of five, the
-- number compared against REFUEL_MIN_STOCK), obs_arm_raw, age.
function M.refuel_base_low_mult(b, need_a, need_s, now)
  local d = {
    fresh = false, low_arm = false, low_sh = false,
    need_arm = false, need_sh = false,
    obs_sh = b.obs_shells,
    obs_arm = b.obs_armour and M.base_armour_steps(b.obs_armour) or nil,
    obs_arm_raw = b.obs_armour,
    age = b.obs_tick and (now - b.obs_tick) or nil,
  }
  if not d.age or d.age >= (C.REFUEL_OBS_STALE or 500) then
    return 1.0, d
  end
  d.fresh = true
  d.need_arm = need_a and true or false
  d.need_sh  = need_s and true or false
  local mult = 1.0
  if d.need_arm and obs_usable_arm_steps(b) < C.REFUEL_MIN_STOCK then
    d.low_arm = true
    mult = mult * (C.REFUEL_LOW_ARMOUR_MULT or 1.0)
  end
  if d.need_sh and M.base_usable_shells(b.obs_shells) < C.REFUEL_MIN_STOCK then
    d.low_sh = true
    mult = mult * (C.REFUEL_LOW_SHELLS_MULT or 1.0)
  end
  return mult, d
end

-- All three rules in order.  Returns "empty" or "low_stock" when the base
-- is skipped; else nil, mult, detail (rule 3).
function M.refuel_base_verdict(b, need_a, need_s, now)
  if M.refuel_base_empty(b, need_a, need_s) then return "empty" end
  if M.refuel_base_low_stock(b, need_a, need_s, now) then return "low_stock" end
  if M.refuel_base_no_usable_armour(b, need_a, need_s, now) then return "low_stock" end
  local mult, d = M.refuel_base_low_mult(b, need_a, need_s, now)
  return nil, mult, d
end

-- =========================================================================
-- REFUEL PAD PARK (C.REFUEL_PAD_PARK, Andrew 2026-12-05).  Chew Toy 3 bot0
-- t=5400: bases #11 and #12 sat 8.5 / 8.6 tiles from a neutral pill, so the
-- pad-reach test called them hit (one corner of each tile was in range) and
-- the tank drove 28 tiles to base #10.  The engine fires when the euclidean
-- distance from the PILL tile centre to the TANK world position is <= 8.0
-- tiles, and the engine refuels anywhere on the base tile, so a tank that
-- parks in the far part of the tile is not shot at all.
--
-- Per live hostile/neutral pill (the refuel_pad_pill_reach filter), with
-- d = tile-centre distance in tiles:
--   d >  PILL_FIRE_RANGE + REFUEL_PAD_TANK_OFFSET  -- cannot reach the tile
--   d <= PILL_FIRE_RANGE - REFUEL_PAD_TANK_OFFSET  -- covers the whole tile
--   otherwise                                      -- partial
-- Only a base whose reaching pills are ALL partial gets the detail pass: a
-- 5x5 grid of park points, REFUEL_PARK_EDGE_MARGIN tiles in from the tile
-- edges.  A point is safe when every partial pill is more than
-- PILL_FIRE_RANGE + REFUEL_PARK_MARGIN tiles from it.  The pick is the point
-- whose NEAREST partial pill is farthest away (first in scan order on a tie).
--
-- Returns ONE reused result table (no allocation per call); read it before
-- the next call.  Fields:
--   cls     "none" | "partial" | "full"
--   safe    true when cls == "partial" and a safe point exists
--   tx, ty  the park point in tiles (absolute, fractional); wx, wy in wu
--   margin  best point's nearest-pill distance - PILL_FIRE_RANGE (tiles),
--           for the best point whether or not it is safe (nil if not run)
--   n, ids[], ds[], pmx[], pmy[]  the partial pills, sorted by id
--   full_id, full_d  the nearest full-cover pill (cls "full"), else nil
-- =========================================================================
local PARK_R = { cls = "none", safe = false, n = 0,
                 ids = {}, ds = {}, pmx = {}, pmy = {} }
function M.refuel_pad_park(world, mx, my)
  local R = PARK_R
  R.cls, R.safe, R.n = "none", false, 0
  R.tx, R.ty, R.wx, R.wy, R.margin = nil, nil, nil, nil, nil
  R.full_id, R.full_d = nil, nil
  local fire = C.PILL_FIRE_RANGE or 8
  local off  = C.REFUEL_PAD_TANK_OFFSET or 0.7071
  local hi, lo = fire + off, fire - off
  local ids, ds, pmx, pmy = R.ids, R.ds, R.pmx, R.pmy
  local n = 0
  local pills = world and world.pills
  if pills then
    for id, p in pairs(pills) do
      if (p.owner == "hostile" or p.owner == "neutral")
         and (p.health or 0) > 0
         and not p.in_tank and not p.carrier and not p._synth_carry then
        local d = M.edist(p.mx, p.my, mx, my)
        if d <= lo then
          if R.full_id == nil or d < R.full_d
             or (d == R.full_d and id < R.full_id) then
            R.full_id, R.full_d = id, d
          end
        elseif d <= hi then
          -- insertion by id, so logs and sums are the same in every replay
          n = n + 1
          local i = n
          while i > 1 and ids[i - 1] > id do
            ids[i], ds[i], pmx[i], pmy[i] = ids[i - 1], ds[i - 1], pmx[i - 1], pmy[i - 1]
            i = i - 1
          end
          ids[i], ds[i], pmx[i], pmy[i] = id, d, p.mx, p.my
        end
      end
    end
  end
  R.n = n
  if R.full_id ~= nil then R.cls = "full"; return R end
  if n == 0 then return R end
  R.cls = "partial"
  local e    = C.REFUEL_PARK_EDGE_MARGIN or 0.15
  local need = fire + (C.REFUEL_PARK_MARGIN or 0.15)
  local step = (1 - 2 * e) / 4
  local best_m, bx, by = -math.huge, nil, nil
  for j = 0, 4 do
    local py = my + e + step * j
    for i = 0, 4 do
      local px = mx + e + step * i
      local m = math.huge
      for k = 1, n do
        local dx, dy = px - (pmx[k] + 0.5), py - (pmy[k] + 0.5)
        local dd = math.sqrt(dx * dx + dy * dy)
        if dd < m then m = dd end
      end
      if m > best_m then best_m, bx, by = m, px, py end
    end
  end
  R.tx, R.ty, R.margin = bx, by, best_m - fire
  R.wx = math.floor(bx * 256 + 0.5)
  R.wy = math.floor(by * 256 + 0.5)
  R.safe = best_m > need
  return R
end

-- Debug text for one refuel_pad_park result (debug logs only).
function M.refuel_park_desc(R)
  local parts = {}
  if R.full_id ~= nil then
    parts[#parts + 1] = string.format("#%s full %.2f", tostring(R.full_id), R.full_d)
  end
  for k = 1, R.n do
    parts[#parts + 1] = string.format("#%s %.2f", tostring(R.ids[k]), R.ds[k])
  end
  local s = R.cls .. "{" .. table.concat(parts, ", ") .. "}"
  if R.cls == "partial" then
    if R.safe then
      s = s .. string.format(" park (%.2f,%.2f) margin %.2f > %.2f",
        R.tx, R.ty, R.margin, C.REFUEL_PARK_MARGIN or 0.15)
    else
      s = s .. string.format(" no safe point (best (%.2f,%.2f) margin %.2f <= %.2f)",
        R.tx, R.ty, R.margin, C.REFUEL_PARK_MARGIN or 0.15)
    end
  end
  return s
end

-- Is world point (wx, wy) out of fire range + REFUEL_PARK_MARGIN of every
-- pill in the flat list pills = { mx1, my1, mx2, my2, ... }?  Steering's
-- "parked in the safe part of the base" test.
function M.refuel_park_clear(pills, wx, wy)
  local need = ((C.PILL_FIRE_RANGE or 8) + (C.REFUEL_PARK_MARGIN or 0.15)) * 256
  for k = 1, #pills, 2 do
    local dx = wx - (pills[k] * 256 + 128)
    local dy = wy - (pills[k + 1] * 256 + 128)
    if dx * dx + dy * dy <= need * need then return false end
  end
  return true
end

-- Live game rules -> physics constants (see live_physics.lua). Reached
-- through U so Brain.think needs no new upvalue.
M.live_physics = require("live_physics")

-- ---- The builder blast shape (the lgm_blast_shape rule) -----------------
-- The area of open ground an explosion kills a builder in (src/bolo/lgm.c
-- lgmBlastCatches, internal/lgm.h lgmBlastOpenGroundCatches). dx, dy are the
-- explosion's place less the man's, in world units.
--   0  "Half-square circle": dx^2 + dy^2 <= 128^2 (LGM_SHELL_KILL_RADIUS_WU).
--      The classic shape before 2.2.2, and what the brain modelled before
--      the rule.
--   1  "Mac Bolo box": |dx| < 128 and |dy| < 128.
--   2  "Mac Bolo equivalent area circle": dx^2 + dy^2 <= 144^2. The
--      classic shape from 2.2.2.
-- Every shape also stops at the pill_range rule, as the engine's does: a
-- man further than C.LGM_BLAST_PILL_RANGE_WU from the explosion is safe.
-- Classic pill_range (2048) is far past every shape.
-- The shape is C.LGM_BLAST_SHAPE and the limit C.LGM_BLAST_PILL_RANGE_WU,
-- which live_physics.lua group BLAST sets from info.rules each think. With
-- C.LIVE_PHYSICS or C.LIVE_PHYSICS_BLAST off, or no rule sent, they keep
-- their base values: shape 2 and 2048 (PRESETS.keel: shape 0).
-- A solid square (a wall, a live pill, a base) keeps the square rule, which
-- this does not cover.
function M.lgm_blast_shape()
  local s = C.LGM_BLAST_SHAPE
  if s == 1 or s == 2 then return s end
  return 0
end

-- The pill_range limit, in world units: nil when there is none.
local function blast_limit()
  local pr = C.LGM_BLAST_PILL_RANGE_WU
  if type(pr) ~= "number" then return nil end
  return pr
end
M.lgm_open_blast_limit = blast_limit

-- Whether an open-ground explosion dx, dy from the man kills him.
function M.lgm_open_blast_catches(dx, dy)
  local d2 = dx * dx + dy * dy
  local pr = blast_limit()
  if pr and (pr < 0 or d2 > pr * pr) then return false end
  local shape = M.lgm_blast_shape()
  if shape == 1 then
    local h = C.LGM_BLAST_MAC_BOX_HALF_WU or 128
    return dx > -h and dx < h and dy > -h and dy < h
  end
  local r = (shape == 2) and (C.LGM_BLAST_MAC_AREA_RADIUS_WU or 144)
                         or (C.LGM_SHELL_KILL_RADIUS_WU or 128)
  return d2 <= r * r
end

-- The same test for a man `perp` world units to the side of a shell's line
-- (unit heading hx, hy), with the shell landing level with him. The circles
-- read perp alone, exactly as the old `perp <= 128` did; the box reads the
-- side offset on each axis. The pill_range limit reads perp, the distance.
function M.lgm_open_blast_catches_perp(perp, hx, hy)
  local pr = blast_limit()
  if pr and (pr < 0 or perp > pr) then return false end
  local shape = M.lgm_blast_shape()
  if shape == 1 then
    return M.lgm_open_blast_catches(-hy * perp, hx * perp)
  end
  local r = (shape == 2) and (C.LGM_BLAST_MAC_AREA_RADIUS_WU or 144)
                         or (C.LGM_SHELL_KILL_RADIUS_WU or 128)
  return perp <= r
end

-- How far the shape reaches along an axis, for drawing: the circle's radius,
-- or the box's half side, cut to the pill_range limit when that is shorter.
function M.lgm_open_blast_reach()
  local shape = M.lgm_blast_shape()
  local r
  if shape == 1 then r = C.LGM_BLAST_MAC_BOX_HALF_WU or 128
  elseif shape == 2 then r = C.LGM_BLAST_MAC_AREA_RADIUS_WU or 144
  else r = C.LGM_SHELL_KILL_RADIUS_WU or 128 end
  local pr = blast_limit()
  if pr and pr < r then r = math.max(pr, 0) end
  return r
end

-- The square tests gh_pt2_old.c copies (pilltake_v2_old.world_inp, inp.c_std). A
-- test that puts its own function in one of these places keeps the Lua.
M.C_COPIED = { in_map = M.in_map, stay_in = M.stay_in, is_water = M.is_water }

return M
