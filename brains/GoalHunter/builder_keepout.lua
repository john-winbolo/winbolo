-- =========================================================================
-- builder_keepout.lua -- C.BUILDER_ENEMY_TANK_KEEPOUT (Andrew, 2026-12-06)
--
-- "bots send out the builder right close by to an enemy tank, too
-- aggressive"; "tick 4954 they basically fed a pill". Debug session
-- 20261205_233341_1_shakedown_oil bot0 t=4788: place_pill sent the builder
-- ~11 tiles to (113,126) with enemy tank p3 2-3 tiles from that square; he
-- died at 4955 and the pill fell dead and neutral on the spot. bot1 then sent
-- a pool rebuild to the same square at 4957 with p3 still beside it.
--
-- The rule: the builder is not sent on a trip when a currently visible enemy
-- tank (state.perc.enemy_tanks: real sightings only, no ghosts) is within the
-- keep-out radius of
--   * the trip's target square, or
--   * any square of the straight walk from the tank's square to the target
--     (one square per step, both ends included). The cheap stand-in for his
--     real walk, as haul_avoid's fallback route.
-- Distance is EUCLIDEAN in squares (Andrew 2026-12-06: "enemy keep-out
-- should be euclidean"): inside when dx*dx + dy*dy <= r*r, a round area, not
-- the old Chebyshev box. The radius is per enemy:
--   BUILDER_ENEMY_BOT_KEEPOUT_TILES   for a bot   (info.player_bots bit set)
--   BUILDER_ENEMY_HUMAN_KEEPOUT_TILES for a human (bit clear, or no number)
-- The tank object's idnum is the owner's player number (util.human_ally_near).
--
-- Exempt (builder.lua send_refused): a player's own place order (goal
-- pill_place) and the emergency drop beside our tank (goal._place_forced,
-- offensive_build / panic: it exists to fight that enemy tank, and fires
-- only with one within OFF_BUILD_THREAT_RANGE 8 of us).
--
-- Placement scan: a candidate square within the radius of a visible enemy
-- tank is not a candidate (M.cand_ctx / ctx.rej, the target test only: the
-- tank drives up before the builder leaves). The trip limit there tests the
-- last tile of the walk only (Ctx.rej, review 2026-12-07).
--
-- No recall: a player brain cannot call the builder back (lgmRecall is a
-- scenario op only; quick_repair.lua outbound_check says the same), so a
-- builder already out is not touched.
--
-- Log (edge-triggered per site: once while the same deny holds):
--   BUILDER_KEEPOUT t= job= target=(x,y) enemy=pN@(x,y) dist= r= bot|human
--     action=deny|reject_cand on=target|path [n=]
-- Knob off: every entry point returns nil / false and nothing is logged.
--
-- C.BUILDER_TRIP_LIMIT (Andrew, 2026-12-07): a second test at the same
-- call sites with the same exemptions (both must pass; runs only where the
-- keep-out knob is on, as the callers gate on it). Tiles, Euclidean, world
-- units / 256. Walk S = our tank -> the target square's centre, L = |S|.
-- d_min = the smallest distance from a visible enemy tank to S; E = that
-- enemy, P = the point of S nearest E. Cover n = our / allied live pills
-- (state.world.pills, owner "friendly", deployed, health > 0) closer to P
-- than E and within COVER_DEG of P->E. d_eff = d_min + COVER_TILES *
-- min(n, COVER_MAX); L_max = max(MIN_TILES, SLOPE * (d_eff - GUN_TILES) +
-- OFFSET), no limit at d_eff >= FREE_TILES. Refuse when L > L_max.
-- C.BUILDER_TRIP_ALL_ENEMIES (Andrew, 2026-12-08): L_max for EVERY visible
-- enemy (each its own P, d, n, d_eff) and the smallest counts; the log's
-- d_min / n / d_eff / enemy are that strictest enemy's. Off = nearest only.
-- Log (edge-triggered per site, as BUILDER_KEEPOUT):
--   BUILDER_TRIP_LIMIT t= job= dest=(x,y) L= d_min= n= d_eff= L_max=
--     enemy=pN -> refuse|ok   (ok only under BRAIN_DEBUG_MODE)
-- Pool row reject: trip_limit(...). The scan logs one line, job=place_scan.
-- =========================================================================

local C      = require("constants")
local print2 = require("print2")

local M = {}

-- The radius for enemy player pn (nil = unknown: the human radius).
function M.radius(info, pn)
  local bots = info and info.player_bots or 0
  if pn and pn >= 0 and bit.band(bots, bit.lshift(1, pn)) ~= 0 then
    return C.BUILDER_ENEMY_BOT_KEEPOUT_TILES or 6, "bot"
  end
  return C.BUILDER_ENEMY_HUMAN_KEEPOUT_TILES or 6, "human"
end

-- The visible enemy tanks this tick: a flat list { mx, my, pn, r, kind }.
-- state.perc.enemy_tanks when perception ran; else the hostile tanks in
-- info.objects. Cached per state.tick. nil = knob off or none seen.
function M.enemies(state, info)
  if not C.BUILDER_ENEMY_TANK_KEEPOUT then return nil end
  local now = state and state.tick or 0
  local memo = state and state._bko_memo
  if memo and memo.tick == now and memo.info == info then return memo.list end
  local list = {}
  local et = state and state.perc and state.perc.enemy_tanks
  if et then
    for _, e in ipairs(et) do
      if e.mx and e.my then
        local r, kind = M.radius(info, e.id)
        list[#list + 1] = { mx = e.mx, my = e.my, pn = e.id, r = r, kind = kind,
                            wx = e.wx and e.wx / 256 or e.mx + 0.5,
                            wy = e.wy and e.wy / 256 or e.my + 0.5 }
      end
    end
  else
    local OT, OH = _G.OBJECT_TANK, _G.OBJECT_HOSTILE or 0
    for _, ob in ipairs(info and info.objects or {}) do
      if ob.type == OT and ob.x and ob.y and bit.band(ob.info or 0, OH) ~= 0 then
        local r, kind = M.radius(info, ob.idnum)
        list[#list + 1] = { mx = bit.rshift(ob.x, 8), my = bit.rshift(ob.y, 8),
                            pn = ob.idnum, r = r, kind = kind,
                            wx = ob.x / 256, wy = ob.y / 256 }
      end
    end
  end
  if #list == 0 then list = nil end
  if state then state._bko_memo = { tick = now, info = info, list = list } end
  return list
end

-- The nearest enemy (by Euclidean distance) inside its radius of (x, y), or
-- nil. Returns the enemy entry and the distance (squares, not squared).
local function hit_at(list, x, y)
  local best, bd2
  for i = 1, #list do
    local e = list[i]
    local dx, dy = x - e.mx, y - e.my
    local d2 = dx * dx + dy * dy
    if d2 <= e.r * e.r and (not bd2 or d2 < bd2) then best, bd2 = e, d2 end
  end
  return best, bd2 and math.sqrt(bd2)
end

-- The trip test. nil = clear (or knob off / no enemy seen). Else a hit
-- { e = enemy, dist, on = "target" | "path" }. (fx, fy) = the walk's start
-- square (the tank's); nil = target test only.
function M.check(state, info, mx, my, fx, fy)
  local list = M.enemies(state, info)
  if not list or not mx or not my then return nil end
  local e, d = hit_at(list, mx, my)
  if e then return { e = e, dist = d, on = "target" } end
  if fx and fy then
    local dx, dy = mx - fx, my - fy
    local n = math.max(dx < 0 and -dx or dx, dy < 0 and -dy or dy)
    for i = 0, n - 1 do
      local x = fx + math.floor(dx * i / n + 0.5)
      local y = fy + math.floor(dy * i / n + 0.5)
      e, d = hit_at(list, x, y)
      if e then return { e = e, dist = d, on = "path" } end
    end
  end
  return nil
end

-- Edge trigger shared by M.log and M.trip_log. root[site] is a small table
-- per site, keyed by the destination square (sub): one record per job +
-- destination, so two pool rows refused on the same tick (same site
-- "pool:<type>", two squares) each keep their own record and each logs once
-- per change, not every tick by turns (review 2026-12-07). A record not
-- touched last tick is stale (the gap rule prints again anyway) and is
-- dropped when the site's table is written. true = print.
local function edge(state, field, site, sub, key, now)
  if not state then return true end
  local root = state[field]
  if not root then root = {}; state[field] = root end
  local recs = root[site]
  if not recs then recs = {}; root[site] = recs end
  local last = recs[sub]
  if last and last.key == key and now - last.tick <= 1 then
    last.tick = now
    return false
  end
  for k, r in pairs(recs) do
    if now - r.tick > 1 then recs[k] = nil end
  end
  recs[sub] = { key = key, tick = now }
  return true
end

-- One BUILDER_KEEPOUT line, edge-triggered per site and destination:
-- printed when the key changes or the same deny comes back after a gap of
-- more than one tick. Key = (target, enemy player, action); the enemy's
-- square is not in it, so a tank moving about keeps one line. key_ov
-- replaces it (the scan's reject_cand line keys on the enemy player only,
-- with one record for the site whatever the square).
function M.log(state, now, job, mx, my, hit, action, extra, key_ov)
  local e = hit.e
  local key = key_ov or string.format("%d,%d|%s|%s", mx, my, tostring(e.pn), action)
  local site = tostring(job)
  local sub = key_ov and "*" or (my * 256 + mx)
  if not edge(state, "_bko_log", site, sub, key, now) then return end
  print2(string.format(
    "BUILDER_KEEPOUT t=%d job=%s target=(%d,%d) enemy=p%s@(%d,%d) dist=%.1f r=%d %s action=%s on=%s%s",
    now or 0, site, mx, my, tostring(e.pn), e.mx, e.my, hit.dist, e.r, e.kind,
    action, hit.on, extra and (" " .. extra) or ""))
end

-- ── C.BUILDER_TRIP_LIMIT (Andrew, 2026-12-07) ────────────────────────────
-- Our and allied live deployed pills as we know them, as a flat list of
-- centres { x1, y1, x2, y2, ... }. Cached per state.tick.
local function cover_pills(state)
  local now = state and state.tick or 0
  local w = state and state.world
  local memo = state and state._btl_pills
  if memo and memo.tick == now and memo.w == w then return memo.list end
  local list = {}
  for _, p in pairs(w and w.pills or {}) do
    if p.owner == "friendly" and (p.health or 0) > 0 and p.mx and p.my
       and not (p.in_tank or p.carrier or p._synth_carry) then
      list[#list + 1] = p.mx + 0.5
      list[#list + 1] = p.my + 0.5
    end
  end
  if state then state._btl_pills = { tick = now, w = w, list = list } end
  return list
end

local function trip_lmax(d)
  if d >= (C.BUILDER_TRIP_FREE_TILES or 23) then return math.huge end
  return math.max(C.BUILDER_TRIP_MIN_TILES or 2,
                  (C.BUILDER_TRIP_SLOPE or 0.67) * (d - (C.BUILDER_TRIP_GUN_TILES or 7))
                  + (C.BUILDER_TRIP_OFFSET or 0.16))
end

-- The covering pills for enemy e at P = (px, py), d2 = |P->e|^2.
local function cover_count(pills, e, px, py, d2)
  local n = 0
  local ex, ey = e.wx - px, e.wy - py
  local cm = math.cos(math.rad(C.BUILDER_TRIP_COVER_DEG or 30))
  local cm2 = cm * cm
  for j = 1, #pills, 2 do
    local ux, uy = pills[j] - px, pills[j + 1] - py
    local u2 = ux * ux + uy * uy
    if u2 < d2 then
      if u2 == 0 then
        n = n + 1
      else
        local dot = ux * ex + uy * ey
        if dot > 0 and dot * dot >= cm2 * u2 * d2 then n = n + 1 end
      end
    end
  end
  return n
end

-- C.BUILDER_TRIP_ALL_ENEMIES (Andrew, 2026-12-08): L_max per enemy, the
-- smallest wins (tie: the nearer enemy). Cover only raises L_max, so an
-- enemy whose no-cover L_max is above the best so far is not counted, and
-- in quick mode one whose no-cover L_max is already >= L (cannot refuse)
-- is not counted either (n 0, as the nearest-only quick exit).
local function trip_eval_all(list, pills, tx, ty, sx, sy, L2, L, quick)
  local ct, cmax = C.BUILDER_TRIP_COVER_TILES or 3, C.BUILDER_TRIP_COVER_MAX or 2
  local be, bd, bn, bdeff, blmax
  for i = 1, #list do
    local e = list[i]
    local t = 0
    if L2 > 0 then
      t = ((e.wx - tx) * sx + (e.wy - ty) * sy) / L2
      if t < 0 then t = 0 elseif t > 1 then t = 1 end
    end
    local px, py = tx + t * sx, ty + t * sy
    local qx, qy = e.wx - px, e.wy - py
    local d2 = qx * qx + qy * qy
    local d = math.sqrt(d2)
    local lmax = trip_lmax(d)
    local n = 0
    if lmax ~= math.huge and not (quick and L <= lmax) and not (blmax and lmax > blmax) then
      n = cover_count(pills, e, px, py, d2)
      lmax = trip_lmax(d + ct * math.min(n, cmax))
    end
    if not blmax or lmax < blmax or (lmax == blmax and d < bd) then
      be, bd, bn, blmax = e, d, n, lmax
      bdeff = d + ct * math.min(n, cmax)
    end
  end
  if not be then return false, L end
  return L > blmax, L, bd, bn, bdeff, blmax, be
end

-- The trip test for the walk (tx, ty) -> (dx, dy) (tiles, floats). Returns
-- refuse, L, d_min, n, d_eff, L_max, enemy; enemy nil = none seen (allow).
-- quick = the scan: cover is counted only when it could change the answer
-- (n then 0 on an allow).
local function trip_eval(list, pills, tx, ty, dx, dy, quick)
  local sx, sy = dx - tx, dy - ty
  local L2 = sx * sx + sy * sy
  local L = math.sqrt(L2)
  if C.BUILDER_TRIP_ALL_ENEMIES then
    return trip_eval_all(list, pills, tx, ty, sx, sy, L2, L, quick)
  end
  local best, bd2, bpx, bpy
  for i = 1, #list do
    local e = list[i]
    local t = 0
    if L2 > 0 then
      t = ((e.wx - tx) * sx + (e.wy - ty) * sy) / L2
      if t < 0 then t = 0 elseif t > 1 then t = 1 end
    end
    local px, py = tx + t * sx, ty + t * sy
    local qx, qy = e.wx - px, e.wy - py
    local d2 = qx * qx + qy * qy
    if not bd2 or d2 < bd2 then best, bd2, bpx, bpy = e, d2, px, py end
  end
  if not best then return false, L end
  local d_min = math.sqrt(bd2)
  local l0 = trip_lmax(d_min)
  if quick and L <= l0 then return false, L, d_min, 0, d_min, l0, best end
  local n = 0
  if l0 ~= math.huge then
    n = cover_count(pills, best, bpx, bpy, bd2)
  end
  local d_eff = d_min + (C.BUILDER_TRIP_COVER_TILES or 3) * math.min(n, C.BUILDER_TRIP_COVER_MAX or 2)
  local L_max = trip_lmax(d_eff)
  return L > L_max, L, d_min, n, d_eff, L_max, best
end

-- The trip test for a send to square (mx, my). nil = knob off, no tank
-- position or no enemy seen; else { trip = true, refuse, L, d_min, n,
-- d_eff, L_max, e }.
function M.trip(state, info, mx, my)
  if not C.BUILDER_TRIP_LIMIT or not mx or not my then return nil end
  if not (info and info.tankx and info.tanky) then return nil end
  local list = M.enemies(state, info)
  if not list then return nil end
  local refuse, L, d_min, n, d_eff, L_max, e =
    trip_eval(list, cover_pills(state), info.tankx / 256, info.tanky / 256, mx + 0.5, my + 0.5, false)
  if not e then return nil end
  return { trip = true, refuse = refuse, L = L, d_min = d_min, n = n,
           d_eff = d_eff, L_max = L_max, e = e }
end

-- One BUILDER_TRIP_LIMIT line, edge-triggered per site and destination like
-- M.log (key = dest, enemy player, verdict; key_ov replaces it).
function M.trip_log(state, now, job, mx, my, th, extra, key_ov)
  local verdict = th.refuse and "refuse" or "ok"
  local key = key_ov or string.format("%d,%d|%s|%s", mx, my, tostring(th.e.pn), verdict)
  local site = tostring(job)
  local sub = key_ov and "*" or (my * 256 + mx)
  if not edge(state, "_btl_log", site, sub, key, now) then return end
  print2(string.format(
    "BUILDER_TRIP_LIMIT t=%d job=%s dest=(%d,%d) L=%.1f d_min=%.1f n=%d d_eff=%.1f L_max=%.1f enemy=p%s -> %s%s",
    now or 0, site, mx, my, th.L, th.d_min, th.n, th.d_eff, th.L_max,
    tostring(th.e.pn), verdict, extra and (" " .. extra) or ""))
end

-- A send site's test: true = do not send (logged action=deny). The walk
-- starts on the tank's square. Then C.BUILDER_TRIP_LIMIT (both must pass).
function M.deny(state, info, now, job, mx, my)
  if not C.BUILDER_ENEMY_TANK_KEEPOUT then return false end
  local fx = info and info.tankx and bit.rshift(info.tankx, 8)
  local fy = info and info.tanky and bit.rshift(info.tanky, 8)
  local hit = M.check(state, info, mx, my, fx, fy)
  if hit then
    M.log(state, now or 0, job, mx, my, hit, "deny")
    return true, hit
  end
  local th = M.trip(state, info, mx, my)
  if not th then return false end
  if th.refuse then
    M.trip_log(state, now or 0, job, mx, my, th)
    return true, th
  end
  if BRAIN_DEBUG_MODE then
    M.trip_log(state, now or 0, job, mx, my, th)
  end
  return false
end

-- M.deny's verdict with nothing logged: true = a send to (mx, my) from the
-- tank's square would be refused (keep-out on the target or walk, then the
-- trip limit). builder_pool.slow_build_tile drops such a road tile so the
-- pick falls back to a nearer one (review 2026-12-07).
function M.refused(state, info, mx, my)
  if not C.BUILDER_ENEMY_TANK_KEEPOUT then return false end
  local fx = info and info.tankx and bit.rshift(info.tankx, 8)
  local fy = info and info.tanky and bit.rshift(info.tanky, 8)
  if M.check(state, info, mx, my, fx, fy) then return true end
  local th = M.trip(state, info, mx, my)
  return th and th.refuse or false
end

-- Builder pool winner gate: a row the keep-out refuses gets row.reject
-- (the panel / BP_DENY reason) and true; the next row is asked.
function M.pool_deny(state, info, now, row)
  local no, hit = M.deny(state, info, now, "pool:" .. tostring(row.type), row.mx, row.my)
  if not no then return false end
  if hit.trip then
    row.reject = string.format("trip_limit(p%s L=%.1f L_max=%.1f d_min=%.1f n=%d)",
                               tostring(hit.e.pn), hit.L, hit.L_max, hit.d_min, hit.n)
    row.reject_key = "trip_limit:p" .. tostring(hit.e.pn)
    return true
  end
  row.reject = string.format("enemy_keepout(p%s %s d=%.1f r=%d on=%s)",
                             tostring(hit.e.pn), hit.e.kind, hit.dist, hit.e.r, hit.on)
  row.reject_key = "enemy_keepout:p" .. tostring(hit.e.pn)
  return true
end

-- Placement scan context: nil = knob off or no enemy seen. ctx:rej(cx, cy)
-- = true when the square is inside an enemy's radius (counted; the first
-- one is kept for the log).
local Ctx = {}
Ctx.__index = Ctx
function Ctx.rej(ctx, cx, cy)
  local e, d = hit_at(ctx.list, cx, cy)
  if e then
    ctx.n = ctx.n + 1
    if not ctx.first then ctx.first = { x = cx, y = cy, hit = { e = e, dist = d, on = "target" } } end
    return true
  end
  -- C.BUILDER_TRIP_LIMIT: a place job drives the tank to the spot and the
  -- man walks out about 1 tile (builder.lua sends at pdist <= 1). So the
  -- walk is the segment from the point 1 tile from the square's centre
  -- toward our tank, to the centre (L about 1; shorter when the tank is
  -- nearer). The real send (M.deny) still tests the walk from where the
  -- tank is then (review 2026-12-07).
  if not ctx.tx then return false end
  local ccx, ccy = cx + 0.5, cy + 0.5
  local vx, vy = ctx.tx - ccx, ctx.ty - ccy
  local vl = math.sqrt(vx * vx + vy * vy)
  local sx, sy = ctx.tx, ctx.ty
  if vl > 1 then sx, sy = ccx + vx / vl, ccy + vy / vl end
  local refuse, L, d_min, n, d_eff, L_max, te =
    trip_eval(ctx.list, ctx.pills, sx, sy, ccx, ccy, true)
  if not refuse then return false end
  ctx.tn = ctx.tn + 1
  if not ctx.tfirst then
    ctx.tfirst = { x = cx, y = cy, th = { trip = true, refuse = true, L = L, d_min = d_min,
                                          n = n, d_eff = d_eff, L_max = L_max, e = te } }
  end
  return true
end

function M.cand_ctx(state, info)
  local list = M.enemies(state, info)
  if not list then return nil end
  local ctx = setmetatable({ list = list, n = 0, tn = 0 }, Ctx)
  if C.BUILDER_TRIP_LIMIT and info and info.tankx and info.tanky then
    ctx.tx, ctx.ty = info.tankx / 256, info.tanky / 256
    ctx.pills = cover_pills(state)
  end
  return ctx
end

-- After the scan: one reject_cand line (edge-triggered) naming the first
-- rejected square and how many were rejected; the same for the trip limit
-- (one BUILDER_TRIP_LIMIT job=place_scan line, cands=).
function M.log_cands(state, ctx, now)
  if not ctx then return end
  if ctx.n > 0 and ctx.first then
    local f = ctx.first
    M.log(state, now or 0, "place_scan", f.x, f.y, f.hit, "reject_cand",
          string.format("n=%d", ctx.n), "p" .. tostring(f.hit.e.pn))
  end
  if (ctx.tn or 0) > 0 and ctx.tfirst then
    local f = ctx.tfirst
    M.trip_log(state, now or 0, "place_scan", f.x, f.y, f.th,
               string.format("cands=%d", ctx.tn), "p" .. tostring(f.th.e.pn))
  end
end

return M
