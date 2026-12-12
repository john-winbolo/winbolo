-- =========================================================================
-- longbuild.lua -- three extra spot-score terms for long regular pill builds
-- (C.LONG_BUILD_TERMS, Andrew 2026-12-04). goals.lua reaches this module as
-- M.lb (the goals main chunk is at Lua's 200-local cap, and score_cell is
-- near its upvalue cap, so nothing here is a goals.lua local).
--
--   enm  recent enemy memory: every enemy tank this bot saw (perception's
--        enemy_tanks: its own view + team pill views) keeps its last seen
--        tile for LONG_BUILD_ENEMY_MEMORY_TICKS brain ticks. A cell within
--        LONG_BUILD_ENEMY_RADIUS of that tile pays
--          W x (1 - d / (R + 1)) x (1 - age / T)
--        per tank, Euclidean d, sum capped at LONG_BUILD_ENEMY_CAP. The entry
--        drops when state.tank_dead_at says the tank died after it was seen.
--   fcov friendly cover: +LONG_BUILD_COVER_W per friendly (or allied) live
--        pill within PILL_FIRE_RANGE (Euclidean), at most
--        LONG_BUILD_COVER_MAX pills.
--   sea  outer deep sea: the share of outer-sea tiles in the Euclidean disc
--        of radius PILL_FIRE_RANGE round the cell (in-map tiles only).
--        Penalty = W x max(0, share - FREE) / (1 - FREE). No sea penalty when
--        a friendly base is within PILL_FIRE_RANGE (Euclidean) of the cell.
--   enm + sea is capped at LONG_BUILD_PENALTY_CAP (sea gives way first).
--
-- Outer-sea mask: 4-connected flood fill over deep-sea tiles (C.T_DEEPSEA),
-- seeded from deep sea on the map border (row/col 0 or 255); any other
-- deep-sea component of >= LONG_BUILD_SEA_MIN_COMPONENT tiles is outer too.
-- Unknown tiles (T_UNKNOWN) are not sea. Terrain is read with U.ttype_peek
-- (never U.ttype: that is a change detector, and reading it here would move
-- threat.lua). The work is sliced across brain ticks so one think never pays
-- for a 65,536-tile pass:
--   "scan"  read LB_SCAN_SLICE tiles per tick and count the deep sea;
--   "fill"  if the count changed since the last mask, label components,
--           LB_FILL_SLICE queue pops per tick, then swap in the new mask.
-- A scan starts at the first tick and then every LONG_BUILD_SEA_RESCAN_TICKS
-- brain ticks; the mask is rebuilt only when the known deep-sea count moved.
-- Until the first mask is ready the sea term is 0.
-- =========================================================================

local C = require("constants")
local U = require("util")

local LB = {}

local MAPW = 256
local NTILES = MAPW * MAPW
local LB_SCAN_SLICE = 2048    -- terrain reads per brain tick (32 ticks a pass)
local LB_FILL_SLICE = 4096    -- flood-fill queue pops per brain tick

-- enemy memory: [tank id] = { mx = , my = , t = brain tick last seen }
LB.enm = {}

-- sea state
local sea = {
  outer = nil,        -- ready mask: [k] = true for an outer-sea tile (k = my*256+mx)
  deep_count = -1,    -- known deep-sea count the ready mask was built from
  share = {},         -- memo: [k] = share of outer sea in the disc round k
  next_scan = nil,    -- brain tick the next scan starts at (nil = at once)
  job = nil,          -- the sliced job in progress
}
LB.sea = sea

-- Disc offsets (Euclidean radius PILL_FIRE_RANGE), built once.
local disc_dx, disc_dy = nil, nil
local function disc()
  if disc_dx then return disc_dx, disc_dy end
  local r = C.PILL_FIRE_RANGE or 8
  local r2 = r * r
  disc_dx, disc_dy = {}, {}
  for dy = -r, r do
    for dx = -r, r do
      if dx * dx + dy * dy <= r2 then
        disc_dx[#disc_dx + 1] = dx
        disc_dy[#disc_dy + 1] = dy
      end
    end
  end
  return disc_dx, disc_dy
end

function LB.reset()
  for k in pairs(LB.enm) do LB.enm[k] = nil end
  sea.outer = nil
  sea.deep_count = -1
  sea.share = {}
  sea.next_scan = nil
  sea.job = nil
end

-- ── enemy memory ────────────────────────────────────────────────────────
-- enemy_tanks: perception's list for this tick (entries with id, mx, my).
-- dead: state.tank_dead_at. now: state.tick.
function LB.observe(enemy_tanks, dead, now)
  local enm = LB.enm
  if enemy_tanks then
    for i = 1, #enemy_tanks do
      local et = enemy_tanks[i]
      if et.id ~= nil and et.mx then
        local e = enm[et.id]
        if e then
          e.mx, e.my, e.t = et.mx, et.my, now
        else
          enm[et.id] = { mx = et.mx, my = et.my, t = now }
        end
      end
    end
  end
  local T = C.LONG_BUILD_ENEMY_MEMORY_TICKS or 1500
  for id, e in pairs(enm) do
    local dt = dead and dead[id]
    if (dt and dt >= e.t) or now - e.t >= T then enm[id] = nil end
  end
end

-- Penalty (>= 0) from remembered enemy tanks at (cx, cy).
function LB.enemy_pen(cx, cy, now, dead)
  local W = C.LONG_BUILD_ENEMY_W or 0
  if W == 0 then return 0 end
  local R = C.LONG_BUILD_ENEMY_RADIUS or 8
  local T = C.LONG_BUILD_ENEMY_MEMORY_TICKS or 1500
  local R2 = R * R
  local pen = 0
  for id, e in pairs(LB.enm) do
    local age = now - e.t
    local dt = dead and dead[id]
    if age < T and not (dt and dt >= e.t) then
      local dx, dy = e.mx - cx, e.my - cy
      local d2 = dx * dx + dy * dy
      if d2 <= R2 then
        pen = pen + W * (1 - math.sqrt(d2) / (R + 1)) * (1 - age / T)
      end
    end
  end
  local cap = C.LONG_BUILD_ENEMY_CAP or 100
  if pen > cap then pen = cap end
  return pen
end

-- ── outer-sea mask ──────────────────────────────────────────────────────
-- deep: [k] = true for each known deep-sea tile. Returns [k] = true for each
-- outer-sea tile. Plain (unsliced) version: the tests use it, and step_fill
-- below runs the same labelling in slices.
function LB.outer_mask(deep, min_comp)
  local job = { deep = deep, min_comp = min_comp, k = 0, outer = {}, seen = {} }
  while not LB._fill_step(job, NTILES * 4) do end
  return job.outer
end

local function on_border(k)
  local mx = k % MAPW
  local my = (k - mx) / MAPW
  return mx == 0 or my == 0 or mx == MAPW - 1 or my == MAPW - 1
end

-- One slice of component labelling. Returns true when the whole map is done.
function LB._fill_step(job, budget)
  local deep, seen, outer = job.deep, job.seen, job.outer
  local min_comp = job.min_comp
  while budget > 0 do
    local q = job.q
    if q then
      -- continue the open component
      local head = job.head
      while head <= #q and budget > 0 do
        local k = q[head]
        head = head + 1
        budget = budget - 1
        if on_border(k) then job.border = true end
        local mx = k % MAPW
        if mx > 0 then
          local n = k - 1
          if deep[n] and not seen[n] then seen[n] = true; q[#q + 1] = n end
        end
        if mx < MAPW - 1 then
          local n = k + 1
          if deep[n] and not seen[n] then seen[n] = true; q[#q + 1] = n end
        end
        if k >= MAPW then
          local n = k - MAPW
          if deep[n] and not seen[n] then seen[n] = true; q[#q + 1] = n end
        end
        if k < NTILES - MAPW then
          local n = k + MAPW
          if deep[n] and not seen[n] then seen[n] = true; q[#q + 1] = n end
        end
      end
      job.head = head
      if head > #q then
        if job.border or #q >= min_comp then
          for i = 1, #q do outer[q[i]] = true end
        end
        job.q, job.head, job.border = nil, nil, nil
      end
    else
      -- find the next unlabelled deep tile
      local k = job.k
      while k < NTILES and budget > 0 do
        if deep[k] and not seen[k] then break end
        k = k + 1
        budget = budget - 1
      end
      job.k = k
      if k >= NTILES then return true end
      if budget > 0 then
        seen[k] = true
        job.q, job.head, job.border = { k }, 1, false
        job.k = k + 1
      end
    end
  end
  return false
end

-- Per-tick driver: one slice of the scan or the fill. now = state.tick.
-- peek(mx, my) = terrain type (U.ttype_peek; the tests pass their own).
function LB.sea_step(now, peek)
  if (C.LONG_BUILD_SEA_W or 0) == 0 then return end
  local job = sea.job
  if not job then
    if sea.next_scan and now < sea.next_scan then return end
    job = { phase = "scan", k = 0, deep = {}, n = 0 }
    sea.job = job
  end
  if job.phase == "scan" then
    peek = peek or U.ttype_peek
    local DS = C.T_DEEPSEA
    local deep, k, n = job.deep, job.k, job.n
    local stop = k + LB_SCAN_SLICE
    if stop > NTILES then stop = NTILES end
    while k < stop do
      local mx = k % MAPW
      if peek(mx, (k - mx) / MAPW) == DS then deep[k] = true; n = n + 1 end
      k = k + 1
    end
    job.k, job.n = k, n
    if k >= NTILES then
      if n == sea.deep_count then
        sea.job = nil   -- known deep sea did not move: keep the mask
        sea.next_scan = now + (C.LONG_BUILD_SEA_RESCAN_TICKS or 500)
      else
        sea.job = { phase = "fill", deep = deep, n = n,
                    min_comp = C.LONG_BUILD_SEA_MIN_COMPONENT or 400,
                    k = 0, outer = {}, seen = {} }
      end
    end
  else
    if LB._fill_step(job, LB_FILL_SLICE) then
      sea.outer = job.outer
      sea.deep_count = job.n
      sea.share = {}
      sea.job = nil
      sea.next_scan = now + (C.LONG_BUILD_SEA_RESCAN_TICKS or 500)
    end
  end
end

-- Share of outer-sea tiles in the disc round (cx, cy), memoised per tile.
-- nil while no mask is ready.
function LB.sea_share(cx, cy)
  local outer = sea.outer
  if not outer then return nil end
  local key = cy * MAPW + cx
  local s = sea.share[key]
  if s then return s end
  local ddx, ddy = disc()
  local n_in, n_sea = 0, 0
  for i = 1, #ddx do
    local x, y = cx + ddx[i], cy + ddy[i]
    if x >= 0 and x < MAPW and y >= 0 and y < MAPW then
      n_in = n_in + 1
      if outer[y * MAPW + x] then n_sea = n_sea + 1 end
    end
  end
  s = n_in > 0 and n_sea / n_in or 0
  sea.share[key] = s
  return s
end

function LB.sea_pen_from_share(share)
  local W = C.LONG_BUILD_SEA_W or 0
  if W == 0 or not share then return 0 end
  local free = C.LONG_BUILD_SEA_FREE or 0.25
  local x = share - free
  if x <= 0 then return 0 end
  return W * x / (1 - free)
end

-- ── per-scan context + per-cell terms ──────────────────────────────────
-- Built once per placement scan (eval_place_pill_strategic and the heatmap):
-- friendly live pills and friendly bases from this bot's own world model.
function LB.ctx(state, world)
  local ctx = { now = state.tick or 0, dead = state.tank_dead_at,
                px = {}, py = {}, bx = {}, by = {} }
  for _, p in pairs(world.pills) do
    if p.owner == "friendly" and (p.health or 0) > 0 and not p.in_tank and p.mx then
      ctx.px[#ctx.px + 1] = p.mx; ctx.py[#ctx.py + 1] = p.my
    end
  end
  for _, b in pairs(world.bases) do
    if b.owner == "friendly" and b.mx then
      ctx.bx[#ctx.bx + 1] = b.mx; ctx.by[#ctx.by + 1] = b.my
    end
  end
  return ctx
end

-- Returns enm (<= 0), fcov (>= 0), sea (<= 0), and their sum.
function LB.cell(ctx, cx, cy)
  local r = C.PILL_FIRE_RANGE or 8
  local r2 = r * r
  -- fcov
  local fcov = 0
  local cw = C.LONG_BUILD_COVER_W or 0
  if cw ~= 0 then
    local n, nmax = 0, C.LONG_BUILD_COVER_MAX or 2
    local px, py = ctx.px, ctx.py
    for i = 1, #px do
      local dx, dy = px[i] - cx, py[i] - cy
      if dx * dx + dy * dy <= r2 then
        n = n + 1
        if n >= nmax then break end
      end
    end
    if n > nmax then n = nmax end
    fcov = cw * n
  end
  -- enm
  local enm = LB.enemy_pen(cx, cy, ctx.now, ctx.dead)
  -- sea (waived near a friendly base)
  local seap = 0
  if (C.LONG_BUILD_SEA_W or 0) ~= 0 and sea.outer then
    local waive = false
    local bx, by = ctx.bx, ctx.by
    for i = 1, #bx do
      local dx, dy = bx[i] - cx, by[i] - cy
      if dx * dx + dy * dy <= r2 then waive = true; break end
    end
    if not waive then seap = LB.sea_pen_from_share(LB.sea_share(cx, cy)) end
  end
  -- combined cap: enm keeps its value, sea gives way
  local cap = C.LONG_BUILD_PENALTY_CAP or 120
  if enm + seap > cap then
    seap = math.max(0, cap - enm)
    if enm > cap then enm = cap end
  end
  return 0 - enm, fcov, 0 - seap, fcov - enm - seap
end

-- ── place support terms (C.PLACE_SUPPORT_TERMS, Andrew 2026-12-05) ─────
--   dead     -PLACE_DEAD_COVER_W x share of deep sea (C.T_DEEPSEA, all of
--            it: no free share, no outer-sea mask) in the Euclidean disc
--            dx*dx + dy*dy <= 64 round the cell (tile centres, 197 tiles).
--            An off-map tile counts as deep sea (the map edge is sea); an
--            unknown tile is not sea.
--   fpocket  -PLACE_FOREST_POCKET_W x share of forest (C.T_FOREST) in the
--            disc dx*dx + dy*dy <= 9 (29 tiles). Off-map: not forest.
-- Terrain comes from U.ttype_peek (no change detection; see longbuild's
-- header). Per-scan context: row prefix sums of deep sea and forest, built
-- on first use per row and grown to the right as the scan moves along it, so
-- a tile is read about once per scan and a cell costs 24 row lookups.
-- (r = 8 and r = 3 are fixed by the approved spec, not PILL_FIRE_RANGE.)
local function half_widths(r)
  local hw = {}   -- hw[dy + r + 1] (1-based: array part, not hash)
  for dy = -r, r do
    local h = 0
    while (h + 1) * (h + 1) + dy * dy <= r * r do h = h + 1 end
    hw[dy + r + 1] = h
  end
  return hw
end
local HW8, HW3 = half_widths(8), half_widths(3)
local N8, N3 = 0, 0
for i = 1, 17 do N8 = N8 + 2 * HW8[i] + 1 end
for i = 1, 7 do N3 = N3 + 2 * HW3[i] + 1 end
LB.PLACE_DISC_N8, LB.PLACE_DISC_N3 = N8, N3   -- 197, 29

-- peek(mx, my) = terrain type (default U.ttype_peek; the tests pass their own).
function LB.place_ctx(peek)
  return { peek = peek or U.ttype_peek, rows = {}, reads = 0 }
end

-- Fill row prefix entries for columns x0..x1 (x0 = r.hi + 1 or r.lo).
local function row_fill(pc, r, y, x0, x1)
  local peek, DS, FO = pc.peek, C.T_DEEPSEA, C.T_FOREST
  local d, f = r.d, r.f
  local cd, cf = d[x0 - 1], f[x0 - 1]
  for x = x0, x1 do
    local tt = peek(x, y)
    if tt == DS then cd = cd + 1 elseif tt == FO then cf = cf + 1 end
    d[x], f[x] = cd, cf
  end
  pc.reads = pc.reads + (x1 - x0 + 1)
  r.hi = x1
end

-- Deep-sea and forest counts in row y (in map), columns a..b (in map, a <= b).
local function row_span(pc, y, a, b)
  local r = pc.rows[y]
  if not r or a < r.lo then
    -- Start 8 columns left of the ask: the same row is asked again with a
    -- wider half width as the scan moves down (else it rebuilds each time).
    local hi = r and r.hi or b
    local lo = a - 8
    if lo < 0 then lo = 0 end
    r = { lo = lo, hi = lo - 1, d = { [lo - 1] = 0 }, f = { [lo - 1] = 0 } }
    pc.rows[y] = r
    row_fill(pc, r, y, lo, hi)
  end
  if b > r.hi then row_fill(pc, r, y, r.hi + 1, b) end
  return r.d[b] - r.d[a - 1], r.f[b] - r.f[a - 1]
end

-- Returns dead (<= 0), fpocket (<= 0), deep share (0..1), forest share (0..1).
function LB.place_terms(pc, cx, cy)
  local nd, nf = 0, 0
  local wd = C.PLACE_DEAD_COVER_W or 0
  local wf = C.PLACE_FOREST_POCKET_W or 0
  if wd ~= 0 then
    for dy = -8, 8 do
      local h, y = HW8[dy + 9], cy + dy
      local w = 2 * h + 1
      if y < 0 or y >= MAPW then
        nd = nd + w
      else
        local a, b = cx - h, cx + h
        if a < 0 then a = 0 end
        if b > MAPW - 1 then b = MAPW - 1 end
        if a > b then
          nd = nd + w
        else
          local sd = row_span(pc, y, a, b)
          nd = nd + sd + (w - (b - a + 1))
        end
      end
    end
  end
  if wf ~= 0 then
    for dy = -3, 3 do
      local h, y = HW3[dy + 4], cy + dy
      if y >= 0 and y < MAPW then
        local a, b = cx - h, cx + h
        if a < 0 then a = 0 end
        if b > MAPW - 1 then b = MAPW - 1 end
        if a <= b then
          local _, sf = row_span(pc, y, a, b)
          nf = nf + sf
        end
      end
    end
  end
  local sd, sf = nd / N8, nf / N3
  return 0 - wd * sd, 0 - wf * sf, sd, sf
end

-- Per-tick hook (perception.update, knob on only).
function LB.tick(state, enemy_tanks)
  local now = state.tick or 0
  LB.observe(enemy_tanks, state.tank_dead_at, now)
  LB.sea_step(now)
end

return LB
