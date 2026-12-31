-- =========================================================================
-- place_strategic_v2.lua -- C.PLACE_STRATEGIC_V2 (Andrew, 2026-12-06; Chew
-- Toy 3 Corners bot0 t=30826): "place_pill_strategic v2". Changes only how
-- the placement scan (goals.lua M._eval_pps_body) PICKS a square for a
-- front / aggro placement. The scan itself, score_cell and every reject
-- stay in goals.lua; this module builds the focus list, the band test and
-- the support bonus, and writes the PSV2 log line.
--
-- "Our pills" = friendly OR allied pills on the map (not in a tank, not
-- carried), treated the same everywhere.
-- Support of pill P = the number of OTHER our pills that are ALIVE (health
-- > 0) within PSV2_SUPPORT_R (4.5, Euclidean, centre to centre). Dead pills
-- give no support.
-- Front / aggro of our pills = pill_portfolio.role_of (the cached role the
-- portfolio counts use; peek, so no cache time moves).
--
-- Focus list, in order; the first focus with a valid square wins:
--   1 our front/aggro pills with 0 support (dead ones too: a pill built next
--     to a dead pill shoots the enemy that comes to take it);
--   2 enemy pills (alive) and bases on the front/aggro line
--     (pill_portfolio.classify) with no live our pill within PSV2_SUPPORT_R;
--   3 our front/aggro pills with exactly 1 support (dead ones too);
--   4 fallback: the ray from our tank to the enemy-territory centre of mass
--     (mean x, y of the squares with influence < 0); the first front-line
--     square on it (pill_portfolio.near_front, FRONT_NEAR_RADIUS_PLACE) = X.
-- Inside 1-3: alarm FULL > LOW > none (state._alarm_lvl, latest alarm pass), then
-- nearer the tank, then pill before base, then lower id.
-- Candidates: PSV2_BAND_MIN..PSV2_BAND_MAX from the focus centre (focus 4:
-- 0..BAND_MAX), inside the place_r square round the scan centre.
-- Bonus: PSV2_SUPPORT_K x (our front/aggro pills, dead or alive, with < 2
-- support, whose centre is BAND_MIN..BAND_MAX from the square).
-- =========================================================================
local C  = require("constants")
local PP = require("pill_portfolio")
local cpf = require("cpathfinder")
local print2 = require("print2")

local M = {}

local sqrt = math.sqrt

-- An our pill on the map (dead or alive).
function M.ours(p)
  return p ~= nil and (p.owner == "friendly" or p.owner == "allied")
         and not (p.in_tank or p.carrier or p._synth_carry)
         and p.mx ~= nil and p.my ~= nil
end

local function alive(p) return (p.health or 0) > 0 end

-- Sorted keys of a table (numbers first by value, so pairs order never
-- reaches a decision).
local function sorted_keys(t)
  local ks = {}
  for k in pairs(t or {}) do ks[#ks + 1] = k end
  table.sort(ks, function(a, b)
    if type(a) == type(b) then return a < b end
    return type(a) == "number"
  end)
  return ks
end

-- Support of every our pill: { [id] = n }. ours = list of { id, p }.
function M.support_counts(ours, r)
  local r2 = r * r
  local sup = {}
  for i = 1, #ours do
    local a = ours[i]
    local n = 0
    for j = 1, #ours do
      if j ~= i then
        local b = ours[j]
        if alive(b.p) then
          local dx, dy = b.p.mx - a.p.mx, b.p.my - a.p.my
          if dx * dx + dy * dy <= r2 then n = n + 1 end
        end
      end
    end
    sup[a.id] = n
  end
  return sup
end

-- The support of one pill id in world (for tests and logs).
function M.support(world, pid, r)
  local ours = {}
  for _, id in ipairs(sorted_keys(world.pills)) do
    local p = world.pills[id]
    if M.ours(p) then ours[#ours + 1] = { id = id, p = p } end
  end
  return M.support_counts(ours, r or C.PSV2_SUPPORT_R or 4.5)[pid]
end

local ALARM_RANK = { full = 2, low = 1 }

-- Context methods -----------------------------------------------------------
local Ctx = {}
Ctx.__index = Ctx

-- Is square (cx, cy) a candidate of focus f: in its band and inside the
-- place_r square round the scan centre?
function Ctx:in_band(f, cx, cy)
  if math.max(math.abs(cx - self.sx), math.abs(cy - self.sy)) > self.lim then return false end
  local dx, dy = cx - f.mx, cy - f.my
  local d2 = dx * dx + dy * dy
  return d2 >= f.b0 * f.b0 and d2 <= f.b1 * f.b1
end

-- Square box of focus f (map-clamped, inside the place_r square).
function Ctx:box(f)
  local b = math.ceil(f.b1)
  local x0 = math.max(f.mx - b, self.sx - self.lim, 0)
  local x1 = math.min(f.mx + b, self.sx + self.lim, (C.MAP_W or 256) - 1)
  local y0 = math.max(f.my - b, self.sy - self.lim, 0)
  local y1 = math.min(f.my + b, self.sy + self.lim, (C.MAP_W or 256) - 1)
  return x0, x1, y0, y1
end

-- K x (weak pills whose centre is BAND_MIN..BAND_MAX from the square).
-- Returns (bonus, n).
function Ctx:bonus(cx, cy)
  local n = 0
  local b0, b1 = self.bmin * self.bmin, self.bmax * self.bmax
  for i = 1, #self.weak do
    local w = self.weak[i]
    local dx, dy = w.mx - cx, w.my - cy
    local d2 = dx * dx + dy * dy
    if d2 >= b0 and d2 <= b1 then n = n + 1 end
  end
  return self.k * n, n
end

-- The next focus to try: foci 1-3 in order, then the ray focus (computed
-- only when 1-3 are used up). nil when none is left.
function Ctx:next()
  self.i = (self.i or 0) + 1
  local f = self.foci[self.i]
  if f then return f end
  if not self.ray_done then
    self.ray_done = true
    local rf = M.ray_focus(self.state, self)
    if rf then
      self.foci[#self.foci + 1] = rf
      return rf
    end
  end
  return nil
end

-- Enemy-territory centre of mass: mean x, y of every square with influence
-- < 0. Cached on state until the influence stamp set or the tail changes
-- (init.lua state._inf_last_sig / state._tail_tick); without a signature,
-- once per tick. Returns (x, y, n) or nil.
function M.enemy_com(state)
  local key = state._inf_last_sig ~= nil
              and (tostring(state._inf_last_sig) .. "|" .. tostring(state._tail_tick))
              or ("t" .. tostring(state.tick or 0))
  local cc = state._psv2_com
  if cc and cc.key == key then
    if cc.n == 0 then return nil end
    return cc.x, cc.y, cc.n
  end
  local sx, sy, n = 0, 0, 0
  local W = (C.MAP_W or 256) - 1
  local inf = cpf.influence_at
  for y = 0, W do
    for x = 0, W do
      if (inf(x, y) or 0) < 0 then sx, sy, n = sx + x, sy + y, n + 1 end
    end
  end
  cc = { key = key, n = n }
  if n > 0 then cc.x, cc.y = sx / n, sy / n end
  state._psv2_com = cc
  if n == 0 then return nil end
  return cc.x, cc.y, n
end

-- Focus 4: the first front-line square on the ray from the tank to the
-- enemy centre of mass, walked in half-tile steps (squares in order, each
-- once), the tank square included. nil when no COM or no front square.
function M.ray_focus(state, ctx)
  local cx, cy, n = M.enemy_com(state)
  if not cx then return nil end
  local tx, ty = ctx.tmx, ctx.tmy
  local dx, dy = cx - tx, cy - ty
  local L = sqrt(dx * dx + dy * dy)
  local r = C.FRONT_NEAR_RADIUS_PLACE or 0
  local steps = math.floor(L * 2)
  local lx, ly = nil, nil
  for i = 0, steps do
    local t = (L > 0) and (i * 0.5 / L) or 0
    local x = math.floor(tx + dx * t + 0.5)
    local y = math.floor(ty + dy * t + 0.5)
    if x ~= lx or y ~= ly then
      lx, ly = x, y
      if PP.near_front(x, y, r) then
        return { kind = 4, id = nil, mx = x, my = y, b0 = 0, b1 = ctx.bmax,
                 com_x = cx, com_y = cy, com_n = n, n_sq = 0, n_rej = 0 }
      end
    end
  end
  return nil
end

-- Build the per-scan context, or nil when v2 does not apply.
-- o = { tmx, tmy, sx, sy (scan centre), lim (place_r), need (pf_need_cat),
--       targets (pf_targets), counts (pf_counts), tick }
function M.prep(state, world, info, o)
  if not C.PLACE_STRATEGIC_V2 then return nil end
  if o.need ~= "front" and o.need ~= "aggro" then return nil end
  local R    = C.PSV2_SUPPORT_R or 4.5
  local R2   = R * R
  local tick = o.tick or 0
  -- B1: the need's type, plus the other of front / aggro when it is low too.
  local cats = { [o.need] = true }
  local other = (o.need == "front") and "aggro" or "front"
  if ((o.targets[other] or 0) - (o.counts[other] or 0)) > 0 then cats[other] = true end
  -- Our pills, by id.
  local ours = {}
  for _, id in ipairs(sorted_keys(world.pills)) do
    local p = world.pills[id]
    if M.ours(p) then ours[#ours + 1] = { id = id, p = p } end
  end
  local sup = M.support_counts(ours, R)
  -- The latest defend alarm pass (eval_defend_pill_alarm; the pools can
  -- run on different ticks, so no same-tick test).
  local lv = state._alarm_lvl
  local function tdist(mx, my)
    local dx, dy = mx - o.tmx, my - o.tmy
    return sqrt(dx * dx + dy * dy)
  end
  local weak, foci = {}, {}
  local fa = {}   -- our front/aggro pills (id -> role)
  for _, e in ipairs(ours) do
    local role = PP.role_of(e.p, tick, false, true)
    if role == "front" or role == "aggro" then
      fa[e.id] = role
      local s = sup[e.id]
      if s < 2 then
        weak[#weak + 1] = { id = e.id, mx = e.p.mx, my = e.p.my, sup = s }
      end
      if s <= 1 then
        foci[#foci + 1] = {
          kind = (s == 0) and 1 or 3, id = e.id, what = "pill", sub = 0,
          mx = e.p.mx, my = e.p.my, sup = s, role = role,
          dead = not alive(e.p),
          alarm = lv and lv[e.id] or nil,
          d = tdist(e.p.mx, e.p.my),
          b0 = C.PSV2_BAND_MIN or 2, b1 = C.PSV2_BAND_MAX or 4.5,
          n_sq = 0, n_rej = 0 }
      end
    end
  end
  -- Focus 2: enemy pills / bases on the front/aggro line, uncontested.
  local function uncontested(mx, my)
    for _, e in ipairs(ours) do
      if alive(e.p) then
        local dx, dy = e.p.mx - mx, e.p.my - my
        if dx * dx + dy * dy <= R2 then return false end
      end
    end
    return true
  end
  local function add_enemy(id, mx, my, what, sub)
    local cat = PP.classify(mx, my, false)
    if (cat == "front" or cat == "aggro") and uncontested(mx, my) then
      foci[#foci + 1] = {
        kind = 2, id = id, what = what, sub = sub, mx = mx, my = my,
        sup = 0, role = cat, d = tdist(mx, my),
        b0 = C.PSV2_BAND_MIN or 2, b1 = C.PSV2_BAND_MAX or 4.5,
        n_sq = 0, n_rej = 0 }
    end
  end
  for _, id in ipairs(sorted_keys(world.pills)) do
    local p = world.pills[id]
    if p.owner == "hostile" and alive(p) and not p.in_tank and p.mx and p.my then
      add_enemy(id, p.mx, p.my, "epill", 0)
    end
  end
  for _, id in ipairs(sorted_keys(world.bases)) do
    local b = world.bases[id]
    if b.owner == "hostile" and b.mx and b.my then
      add_enemy(id, b.mx, b.my, "ebase", 1)
    end
  end
  table.sort(foci, function(a, b)
    if a.kind ~= b.kind then return a.kind < b.kind end
    local ra, rb = ALARM_RANK[a.alarm] or 0, ALARM_RANK[b.alarm] or 0
    if ra ~= rb then return ra > rb end
    if a.d ~= b.d then return a.d < b.d end
    if a.sub ~= b.sub then return a.sub < b.sub end
    return a.id < b.id
  end)
  return setmetatable({
    state = state, tmx = o.tmx, tmy = o.tmy, sx = o.sx, sy = o.sy, lim = o.lim,
    cats = cats, weak = weak, foci = foci, fa = fa, sup = sup,
    k = C.PSV2_SUPPORT_K or 100,
    bmin = C.PSV2_BAND_MIN or 2, bmax = C.PSV2_BAND_MAX or 4.5,
    f = nil, win = nil,
  }, Ctx)
end

local KIND_NAME = { "zero_sup", "enemy_uncontested", "one_sup", "ray" }

-- Short focus label for rows and logs.
function M.focus_text(f)
  if not f then return "none" end
  if f.kind == 4 then
    return string.format("ray X(%d,%d) com(%.1f,%.1f)", f.mx, f.my, f.com_x or 0, f.com_y or 0)
  end
  return string.format("%s %s#%s@(%d,%d) sup=%d%s%s", KIND_NAME[f.kind], f.what, tostring(f.id),
                       f.mx, f.my, f.sup or 0, f.dead and " dead" or "",
                       f.alarm and (" alarm=" .. f.alarm) or "")
end

-- One PSV2 line per placement pick (printed when it changes; the pool runs
-- the scan many times a second).
function M.report(state, ctx, best_row, best_mx, best_my, now)
  local tried = {}
  local rej = 0
  for i = 1, #ctx.foci do
    local f = ctx.foci[i]
    if f.n_sq > 0 or f == ctx.win then
      tried[#tried + 1] = string.format("%d:%s#%s sq=%d rej=%d", f.kind, f.what or "x",
                                        tostring(f.id or "-"), f.n_sq, f.n_rej)
      rej = rej + f.n_rej
    end
    if f == ctx.win then break end
  end
  local w = {}
  for i = 1, #ctx.weak do
    local e = ctx.weak[i]
    w[#w + 1] = string.format("#%s=%d", tostring(e.id), e.sup)
  end
  local cats = {}
  for _, c in ipairs({ "front", "aggro" }) do if ctx.cats[c] then cats[#cats + 1] = c end end
  local line
  if ctx.win and best_row then
    line = string.format(
      "PSV2 t=%d focus=%s pick=(%d,%d) score=%.1f = normal{%.1f} + K{%.0f = %d x %d weak} (sc4 pen off %.1f) rejects=%d cats=%s weak=[%s] foci=%d tried=[%s]",
      now, M.focus_text(ctx.win), best_mx, best_my, best_row.score,
      best_row.score - (best_row.sc_psv2 or 0), best_row.sc_psv2 or 0, ctx.k,
      best_row.psv2_n or 0, best_row.psv2_sc4 or 0, rej, table.concat(cats, "+"),
      table.concat(w, " "), #ctx.foci, table.concat(tried, " "))
  else
    line = string.format(
      "PSV2 t=%d focus=none -> normal scan rejects=%d cats=%s weak=[%s] foci=%d tried=[%s]",
      now, rej, table.concat(cats, "+"), table.concat(w, " "), #ctx.foci,
      table.concat(tried, " "))
  end
  -- C.PLACE_DEAD_PILL_SPOTS: the dead pills whose squares were scanned
  -- (goals.lua sets ctx.dpl_text; nil = knob off, no change).
  if ctx.dpl_text then line = line .. " dpill=[" .. ctx.dpl_text .. "]" end
  local key = line:gsub("^PSV2 t=%d+ ", "")
  if state._psv2_log ~= key then
    state._psv2_log = key
    print2(line)
  end
end

return M
