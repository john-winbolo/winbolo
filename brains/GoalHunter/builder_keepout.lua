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
-- tank drives up before the builder leaves). The scan has no trip limit
-- (review round 2, 2026-12-08, Andrew: the man walks at most about 1 tile
-- from the spot and L_max is never under BUILDER_TRIP_MIN_TILES 2, so it
-- could never refuse; the real send, M.deny, still tests the walk).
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
-- C.BUILDER_TRIP_REPAIR_BONUS_TILES (Andrew, 2026-12-08): a pill repair
-- (builder pool row type "topup", job "pool:topup") gets L_max + that many
-- tiles; an unlimited L_max stays unlimited. Rebuilds, walls, farming and
-- placements get no bonus. The log line then shows bonus=.
-- Log (edge-triggered per site, as BUILDER_KEEPOUT):
--   BUILDER_TRIP_LIMIT t= job= dest=(x,y) L= d_min= n= d_eff= L_max=
--     [bonus=] enemy=pN -> refuse|ok   (L_max includes the bonus)   (ok only under BRAIN_DEBUG_MODE)
-- Pool row reject: trip_limit(...).
-- =========================================================================

local bit    = require("bitcompat")
local C      = require("constants")
local print2 = require("print2")

local M = {}

-- dossier.lua, loaded on first use (it requires this module too).
local _dossier
local function dossier()
  _dossier = _dossier or require("dossier")
  return _dossier
end

-- C.DOSSIER_SHORT_SEND_TILES (Andrew, 2026-12-28): a send this near the tank
-- is out so briefly that even a good sniper has trouble hitting him, so a step
-- above 5 does not make it stricter (a step below 5 still loosens it). While
-- he is out, his trip keeps the answer from the send (M.trip_start): the live
-- recheck passes its destination, or -1 on the walk back.
local function short_send(state, info, mx, my)
  if not (C.DOSSIER_SNIPER and mx and info and info.tankx and info.tanky) then return false end
  local tr = state and state._trip_out
  if mx < 0 then return tr and tr.short or false end
  if tr and tr.out_seen and tr.mx == mx and tr.my == my then return tr.short or false end
  local r = C.DOSSIER_SHORT_SEND_TILES or 0
  local dx, dy = mx + 0.5 - info.tankx / 256, my + 0.5 - info.tanky / 256
  return dx * dx + dy * dy <= r * r
end
M._short_send = short_send

-- C.DOSSIER_SKIP_PANIC_BUILDS: true = this send is the pill drop of a panic
-- build, an emergency drop or the fallback panic build (goal._panic_build),
-- so every enemy counts as step 5. An offensive build keeps the dossier. builder.lua's
-- send_refused names the square (M.mark_panic_build) before its checks; the
-- mark holds for that tick and square. While he is out, his trip keeps the
-- answer from the send, as with short_send.
local function plain_send(state, mx, my)
  if not (C.DOSSIER_SKIP_PANIC_BUILDS and C.DOSSIER_SNIPER and state and mx) then return false end
  local tr = state._trip_out
  if mx < 0 then return tr and tr.plain or false end
  if tr and tr.out_seen and tr.mx == mx and tr.my == my then return tr.plain or false end
  local p = state._panic_build_send
  return p ~= nil and p.tick == (state.tick or 0) and p.mx == mx and p.my == my
end
M._plain_send = plain_send

function M.mark_panic_build(state, mx, my)
  state._panic_build_send = { tick = state.tick or 0, mx = mx, my = my }
end

-- C.DOSSIER_SNIPER: the race's danger limit and land margin for enemy pn,
-- and its step (nil = step 5, the plain knobs). land = the margin counts.
-- short = a short send (short_send): a step above 5 counts as 5.
-- plain = a panic build's send (plain_send): every step counts as 5.
local function race_terms(state, pn, land, short, plain)
  local lim = C.BUILDER_TRIP_RACE_MAX_DANGER or 0.5
  local margin = land and (C.TRIP_RACE_LAND_MARGIN or 0) or 0
  local step, dl, dm
  if C.DOSSIER_SNIPER and state and not plain then step, dl, dm = dossier().adj(state, pn) end
  if step and short and dl < 0 then step = nil end
  if step then lim, margin = lim + dl, land and math.max(0, margin + dm) or 0 end
  -- C.LONG_SEND: many allied bots = more danger accepted (long_send.lua).
  if C.LONG_SEND and state then lim, margin = require("long_send").race(state, lim, margin) end
  return lim, margin, step
end

-- true = enemy (danger, lim) is worse than the worst so far: the one
-- farthest over its own limit; one limit for all = the highest danger.
local function worse(danger, lim, best)
  if not best then return true end
  if lim == best.lim then return danger > best.danger end
  return danger - lim > best.danger - best.lim
end

-- The radius for enemy player pn (nil = unknown: the human radius).
-- C.DOSSIER_SNIPER: plus the enemy's step offset (dossier.lua; state needed).
function M.radius(info, pn, state)
  local off = 0
  if C.DOSSIER_SNIPER and state then
    local step, _, _, dr = dossier().adj(state, pn)
    if step then off = dr end
  end
  local bots = info and info.player_bots or 0
  local r, kind = C.BUILDER_ENEMY_HUMAN_KEEPOUT_TILES or 6, "human"
  if pn and pn >= 0 and bit.band(bots, bit.lshift(1, pn)) ~= 0 then
    r, kind = C.BUILDER_ENEMY_BOT_KEEPOUT_TILES or 6, "bot"
  end
  -- Third value: the radius for a short send (no larger than the plain one).
  -- Fourth: the radius without the dossier (plain_send).
  local rs, rp = r + math.min(off, 0), r
  r = r + off
  if C.LONG_SEND and state then
    local ls = require("long_send")
    r, rs, rp = ls.keepout(state, r), ls.keepout(state, rs), ls.keepout(state, rp)
  end
  return r, kind, rs, rp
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
        local r, kind, rs, rp = M.radius(info, e.id, state)
        list[#list + 1] = { mx = e.mx, my = e.my, pn = e.id, r = r, rs = rs, rp = rp, kind = kind,
                            wx = e.wx and e.wx / 256 or e.mx + 0.5,
                            wy = e.wy and e.wy / 256 or e.my + 0.5,
                            dir = e.obj and e.obj.direction }
      end
    end
  else
    local OT, OH = _G.OBJECT_TANK, _G.OBJECT_HOSTILE or 0
    for _, ob in ipairs(info and info.objects or {}) do
      if ob.type == OT and ob.x and ob.y and bit.band(ob.info or 0, OH) ~= 0 then
        local r, kind, rs, rp = M.radius(info, ob.idnum, state)
        list[#list + 1] = { mx = bit.rshift(ob.x, 8), my = bit.rshift(ob.y, 8),
                            pn = ob.idnum, r = r, rs = rs, rp = rp, kind = kind,
                            wx = ob.x / 256, wy = ob.y / 256, dir = ob.direction }
      end
    end
  end
  if #list == 0 then list = nil end
  if state then state._bko_memo = { tick = now, info = info, list = list } end
  return list
end

-- ── C.BUILDER_TRIP_RACE_MEMORY (Andrew, 2026-12-13) ──────────────────────
-- The race (M.trip) also counts an enemy tank last seen within
-- C.BUILDER_TRIP_RACE_MEMORY_TICKS brain ticks, at its last-seen square.
-- state._btr_seen[pn] = { tick, mx, my, wx, wy } (wx / wy in tiles), one
-- entry per player number (a tank with no number is not remembered).
-- Fed each tick by perception (M.remember, from this tick's real
-- sightings) and by race_list (from M.enemies). An entry older than the
-- window is dropped. The keep-out (M.check) and the placement scan
-- (M.cand_ctx) still see only tanks in view.
local function seen_put(mem, pn, mx, my, wx, wy, now, dir)
  local r = mem[pn]
  if not r then r = {}; mem[pn] = r end
  r.tick, r.mx, r.my, r.wx, r.wy, r.dir = now, mx, my, wx, wy, dir
end

local function seen_prune(mem, now)
  local win = C.BUILDER_TRIP_RACE_MEMORY_TICKS or 100
  for pn, r in pairs(mem) do
    if now - r.tick > win or now < r.tick then mem[pn] = nil end
  end
end

-- perception.update: this tick's real sightings (perc.enemy_tanks entries:
-- id, mx, my, wx / wy in world units).
function M.remember(state, now, et)
  if not state or not et then return end
  local mem = state._btr_seen
  if not mem then mem = {}; state._btr_seen = mem end
  for i = 1, #et do
    local e = et[i]
    if e.id ~= nil and e.mx and e.my then
      seen_put(mem, e.id, e.mx, e.my,
               e.wx and e.wx / 256 or e.mx + 0.5, e.wy and e.wy / 256 or e.my + 0.5, now,
               e.obj and e.obj.direction)
    end
  end
  seen_prune(mem, now)
end

-- The race's enemy list: the tanks in view (list, from M.enemies; may be
-- nil) plus each remembered tank not in view, at its last-seen square.
-- Entries from memory carry mem = true and seen_t = the last-seen tick.
-- Sorted by player number (pairs order is not fixed). nil = none. Cached
-- per tick and info.
local function race_list(state, info, list)
  if not state then return list end
  local now = state.tick or 0
  local memo = state._btr_mlist
  if memo and memo.tick == now and memo.info == info and memo.src == list then
    return memo.list
  end
  local mem = state._btr_seen
  if not mem then mem = {}; state._btr_seen = mem end
  local inview = {}
  if list then
    for i = 1, #list do
      local e = list[i]
      if e.pn ~= nil then
        inview[e.pn] = true
        seen_put(mem, e.pn, e.mx, e.my, e.wx, e.wy, now, e.dir)
      end
    end
  end
  seen_prune(mem, now)
  local add
  for pn in pairs(mem) do
    if not inview[pn] then add = add or {}; add[#add + 1] = pn end
  end
  local out = list
  if add then
    table.sort(add, function(a, b) return (tonumber(a) or 0) < (tonumber(b) or 0) end)
    out = {}
    for i = 1, list and #list or 0 do out[i] = list[i] end
    for _, pn in ipairs(add) do
      local m = mem[pn]
      local r, kind = M.radius(info, pn, state)
      out[#out + 1] = { mx = m.mx, my = m.my, pn = pn, r = r, kind = kind,
                        wx = m.wx, wy = m.wy, mem = true, seen_t = m.tick, dir = m.dir }
    end
  end
  state._btr_mlist = { tick = now, info = info, src = list, list = out }
  return out
end
M._race_list = race_list

-- The nearest enemy (by Euclidean distance) inside its radius of (x, y), or
-- nil. Returns the enemy entry and the distance (squares, not squared).
-- short = use the short-send radius (e.rs); plain = the one without the
-- dossier (e.rp).
local function hit_at(list, x, y, short, plain)
  local best, bd2
  for i = 1, #list do
    local e = list[i]
    local dx, dy = x - e.mx, y - e.my
    local d2 = dx * dx + dy * dy
    local r = plain and e.rp or short and e.rs or e.r
    if d2 <= r * r and (not bd2 or d2 < bd2) then best, bd2 = e, d2 end
  end
  return best, bd2 and math.sqrt(bd2)
end

-- The trip test. nil = clear (or knob off / no enemy seen). Else a hit
-- { e = enemy, dist, on = "target" | "path" }. (fx, fy) = the walk's start
-- square (the tank's); nil = target test only.
function M.check(state, info, mx, my, fx, fy)
  local list = M.enemies(state, info)
  if not list or not mx or not my then return nil end
  local short, plain = short_send(state, info, mx, my), plain_send(state, mx, my)
  local e, d = hit_at(list, mx, my, short, plain)
  if e then return { e = e, dist = d, on = "target" } end
  if fx and fy then
    local dx, dy = mx - fx, my - fy
    local n = math.max(dx < 0 and -dx or dx, dy < 0 and -dy or dy)
    for i = 0, n - 1 do
      local x = fx + math.floor(dx * i / n + 0.5)
      local y = fy + math.floor(dy * i / n + 0.5)
      e, d = hit_at(list, x, y, short, plain)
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
    "BUILDER_KEEPOUT t=%d job=%s target=(%d,%d) enemy=p%s@(%d,%d) dist=%.1f r=%g %s action=%s on=%s%s",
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
-- enemy whose no-cover L_max is above the best so far is not counted.
local function trip_eval_all(list, pills, tx, ty, sx, sy, L2, L)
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
    if lmax ~= math.huge and not (blmax and lmax > blmax) then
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
local function trip_eval(list, pills, tx, ty, dx, dy)
  local sx, sy = dx - tx, dy - ty
  local L2 = sx * sx + sy * sy
  local L = math.sqrt(L2)
  if C.BUILDER_TRIP_ALL_ENEMIES then
    return trip_eval_all(list, pills, tx, ty, sx, sy, L2, L)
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
  local n = 0
  if l0 ~= math.huge then
    n = cover_count(pills, best, bpx, bpy, bd2)
  end
  local d_eff = d_min + (C.BUILDER_TRIP_COVER_TILES or 3) * math.min(n, C.BUILDER_TRIP_COVER_MAX or 2)
  local L_max = trip_lmax(d_eff)
  return L > L_max, L, d_min, n, d_eff, L_max, best
end

-- ── C.BUILDER_TRIP_RACE (Andrew, 2026-12-10) ─────────────────────────────
-- Replaces the d_min / d_eff formula above (and its repair bonus) when on;
-- the keep-out (M.check) and the leash stay. Case: debug session
-- 20261210_051927_4_helm100d_g066 bot1 t=42891: the top-up of our pill #13
-- was refused (L 10.6 > L_max 5.2) with enemy p2 by the pill: the straight-
-- line formula ignores walls and the enemy's travel time.
--
--   * Builder timeline: he walks the straight line from our tank to the
--     target square's centre (the engine's man does not pathfind), each step
--     at the man speed of the square he is on (C.MAN_SPEED, the engine's
--     mapGetManSpeed table: grass / road 16 wu/tick, forest 8, swamp /
--     crater / rubble 4; a 0 square = MAN_SPEED_BLESSED), builds for
--     rules.lgm_build_ticks (C.LGM_BUILD_TIME), and walks the same way back
--     to our tank (assumed to wait where it is). Trip tiles = each square of
--     the walk out, the target square once (tested at the END of the build),
--     each square of the walk back; tick = when he steps onto it.
--   * Each visible enemy: A* (cpf_cost_to, the brain's pathfinder with the
--     engine terrain costs; the binding's own node budget; 0 shells so a
--     wall is not a door) from its square to the target square, traced with
--     cpf_trace_last_search. It drives along that path at C.MAP_SPEED
--     (the rules' tank speeds) for the builder's ticks, and stops at the
--     path's end or on a square it cannot drive (speed 0). No path to the
--     target (a pill's square): to the target's neighbour toward the enemy.
--     No path at all: it stays put.
--   * A trip tile is a danger tile when, at the builder's tick there, the
--     enemy is within C.BUILDER_TRIP_GUN_TILES (7) of the tile's centre and
--     steering.shot_path_clear says its shell reaches the tile (walls, live
--     pills and bases block, as for our own shots).
--   * danger = danger tiles / trip tiles, the worst enemy. Send when
--     danger <= C.BUILDER_TRIP_RACE_MAX_DANGER.
--   * Push-back: each of our shells in flight (labelled FRIENDLY: ours or an
--     ally's tank; or NEUTRAL with a friendly / allied pill as its nearest
--     muzzle on the back-ray, as perception.shell_source_class finds it)
--     whose forward path passes within BUILDER_TRIP_PUSH_NEAR_TILES of an
--     enemy tank's centre pushes that enemy along the averaged shell
--     direction by min(PUSH_MAX, PUSH_PER_SHELL x shells) tiles. Its A*
--     starts from the pushed spot; a spot it cannot drive on is moved back
--     toward the tank PUSH_PER_SHELL at a time.
-- Cache: per tick, the pushes once and one result per (target, our square).
-- Log: BUILDER_TRIP_RACE t= job= dest=(x,y) danger= (nd/nt) max= enemy=pN
--   [mem_seen_t= mem_at=(x,y)]  (C.BUILDER_TRIP_RACE_MEMORY: a remembered
--   tank, not in view, set the verdict)
--   push= us= -> refuse|ok   (ok only under BRAIN_DEBUG_MODE). Pool row
--   reject: trip_race(...).
local race = {}
M._race = race

-- Overridable in unit tests (C bindings).
race.shot_clear = function(world, ox, oy, tx, ty)
  local S = require("steering")
  return S.shot_path_clear({ objects = {} }, world, tx, ty,
                           bit.rshift(tx, 8), bit.rshift(ty, 8), 0, ox, oy)
end

local function ttype(mx, my)
  if mx < 0 or mx > 255 or my < 0 or my > 255 then return nil end
  return bit.band(get_terrain(mx, my), 0x0F)
end

local function man_speed(mx, my)
  local tt = ttype(mx, my)
  local s = tt and C.MAN_SPEED and C.MAN_SPEED[tt]
  if not s or s <= 0 then return C.MAN_SPEED_BLESSED or 16 end
  return s
end

-- An ENEMY tank's top speed: C.MAP_SPEED, the rules only (live_physics
-- scales it; we cannot see the enemy's own speed modifier). Not
-- C.TERRAIN_SPEED, which is our own tank's speed x our own modifier.
local function tank_speed(mx, my)
  local tt = ttype(mx, my)
  local ts = C.MAP_SPEED or C.TERRAIN_SPEED
  return (tt and ts and ts[tt]) or 0
end

-- The man's straight walk (x0, y0) -> (x1, y1) (tiles, floats) from tick t0:
-- appends { mx, my, t } for each square he steps onto (the first square
-- included) to out. Returns the arrival tick. dense (optional,
-- C.TRIP_RACE_PROJECT_NAV): gets his place { x, y } after each step.
local function walk(out, x0, y0, x1, y1, t0, dense)
  local dx, dy = x1 - x0, y1 - y0
  local len = math.sqrt(dx * dx + dy * dy)
  local x, y, t = x0, y0, t0
  local cmx, cmy = math.floor(x), math.floor(y)
  out[#out + 1] = { cmx, cmy, t }
  if len <= 0 then return t end
  local ux, uy = dx / len, dy / len
  local left = len
  while left > 0 do
    local step = man_speed(cmx, cmy) / 256
    if step > left then
      t = t + left / step
      step = left
    else
      t = t + 1
    end
    x, y = x + ux * step, y + uy * step
    left = left - step
    if dense then dense[#dense + 1] = { x, y } end
    local nmx, nmy = math.floor(x), math.floor(y)
    if nmx ~= cmx or nmy ~= cmy then
      cmx, cmy = nmx, nmy
      out[#out + 1] = { cmx, cmy, t }
    end
  end
  return t
end

-- The trip tiles { {mx, my, tick}, ... } for a send from (sx, sy) (tiles,
-- floats: our tank) to square (mx, my). The target square appears once, at
-- the end of the build.
function race.timeline(info, sx, sy, mx, my)
  local tx, ty = mx + 0.5, my + 0.5
  local out = {}
  local t_arr = walk(out, sx, sy, tx, ty, 0)
  -- The walk out's last entry is the target square (unless he starts on it).
  local last = out[#out]
  if last[1] == mx and last[2] == my then out[#out] = nil end
  local rules = info and info.rules
  local dwell = (rules and rules.lgm_build_ticks) or C.LGM_BUILD_TIME or 20
  local t_done = t_arr + dwell
  out[#out + 1] = { mx, my, t_done }
  local back = {}
  walk(back, tx, ty, sx, sy, t_done)
  for i = 2, #back do out[#out + 1] = back[i] end   -- back[1] = the target
  return out
end

-- The enemy's drive as a list of nodes { x, y, t } (tiles, square centres
-- after the start; t = arrival tick), from (ex, ey) along the A* path to
-- square (mx, my). Stops on a square it cannot drive. A target the A*
-- cannot end on (a pill's square, a wall) is not reached: then the drive
-- ends on the target's neighbour toward the enemy (diagonal first, then
-- the two straight ones), so at most 4 A* per enemy.
local function sgn(v) return v > 0 and 1 or (v < 0 and -1 or 0) end
-- The C A* cost cap for a drive of t ticks (BUILDER_TRIP_RACE_FAST): the
-- most pathfinder cost a drive of t ticks can take on the terrain costs
-- (cpathfinder DEFAULTS) at C.MAP_SPEED: t * max(cost * speed) / 256, plus
-- two diagonal steps of the dearest drivable square. The C search caps the
-- drive part of its cost only (terrain and turns; danger, mines and overlay
-- steer the route but do not use up the cap). Turns are not in this bound,
-- so a drive with many turns stops a little short of its t-tick reach.
-- nil = no cap (no cost table).
function race.cost_cap(t)
  local cpf = package.loaded["cpathfinder"]
  local tc = type(cpf) == "table" and cpf.DEFAULTS and cpf.DEFAULTS.terrain_cost
  local ts = C.MAP_SPEED or C.TERRAIN_SPEED
  if not tc or not ts then return nil end
  local r, cmax = 0, 0
  for tt, c in pairs(tc) do
    local v = ts[tt]
    if type(c) == "number" and c < 9999 and type(v) == "number" and v > 0 then
      if c * v > r then r = c * v end
      if c > cmax then cmax = c end
    end
  end
  if r <= 0 then return nil end
  return t * r / 256 + 2 * 1.41 * cmax
end

-- The enemy-view danger window (BUILDER_TRIP_RACE_FAST): what the enemy
-- most likely has as its pill danger on the C.BUILDER_TRIP_RACE_ENEMY_GRID
-- square window centred on (mx, my): danger from our green pills and live
-- neutral pills (the same per-pill stamp, occlusion and crossfire as our own
-- grid, gh_threat.enemy_view_window), none from pills we see as red (they
-- shield it as our pills shield us). Returns { x0, y0, size, vals } or
-- false (no gh_threat).
function race.enemy_window(world, mx, my)
  local size = C.BUILDER_TRIP_RACE_ENEMY_GRID or 15
  local x0, y0 = mx - math.floor(size / 2), my - math.floor(size / 2)
  local g = rawget(_G, "gh_threat")
  if type(g) ~= "table" or type(g.enemy_view_window) ~= "function" then return false end
  local px, py, pa, ph, n = {}, {}, {}, {}, 0
  local ox, oy, on = {}, {}, 0
  -- C.TRIP_RACE_OWNER_AGREE: the same owner rule as the shell test in
  -- race.enemies (a carried pill is skipped, "allied" is ours).
  local agree = C.TRIP_RACE_OWNER_AGREE
  for _, pm in pairs((world and world.pills) or {}) do
    local hp = pm.health or 0
    if hp > 0 and not (agree and pm.in_tank) then
      if pm.owner == "friendly" or pm.owner == "neutral"
         or (agree and pm.owner == "allied") then
        n = n + 1
        px[n], py[n], pa[n], ph[n] = pm.mx, pm.my, pm.anger or 0, hp
      elseif pm.owner == "hostile" then
        on = on + 1
        ox[on], oy[on] = pm.mx, pm.my
      end
    end
  end
  local ok, vals = pcall(g.enemy_view_window, x0, y0, size, px, py, pa, ph, n,
                         ox, oy, on, C.PILL_DANGER_MULT or 1.0,
                         C.PILL_DANGER_LIVE_TERRAIN == true,
                         C.CROSSFIRE_MULTIPLIER_ENABLED == true)
  if not ok or type(vals) ~= "table" then return false end
  return { x0, y0, size, vals }
end

-- true = a live pill stands on square (mx, my): the tank cannot drive there.
function race.pill_on(world, mx, my)
  for _, pm in pairs((world and world.pills) or {}) do
    if pm.mx == mx and pm.my == my and (pm.health or 0) > 0 then return true end
  end
  return false
end

-- race.drive_path: the A* part, the traced path { x1, y1, ... } or nil
-- (stays put). race.drive_nodes: the drive along it, traced up to t_cap
-- (nil = to the end).
-- t_cap (BUILDER_TRIP_RACE_FAST): ONE capped enemy-view C A* (cost cap
-- race.cost_cap(t_cap), danger window win from race.enemy_window loaded
-- first) in place of up to 4 full ones: the target if reached, else the
-- first of its 3 neighbours below that the search closed, else the closed
-- square nearest the target (where the enemy is when the trip ends).
-- A target the tank cannot drive onto (blocked = a live pill there, or a
-- square of speed 0) is not searched for: the A* aims at the first
-- drivable neighbour of the 3 instead, so the search ends there. (A search
-- for a square it can never reach runs until the cap or the node budget,
-- and the budget can run out far from the target.)
-- Returns path, complete (true = not cut by the cap, good for any t_cap).
function race.drive_path(ex, ey, mx, my, t_cap, win, blocked)
  local smx, smy = math.floor(ex), math.floor(ey)
  if smx == mx and smy == my then return nil, true end
  local path
  local sx, sy = sgn(smx - mx), sgn(smy - my)
  local goals = { { mx, my }, { mx + sx, my + sy }, { mx + sx, my }, { mx, my + sy } }
  if t_cap and type(cpf_cost_to) == "function" and type(cpf_last_search_best) == "function" then
    local cap = race.cost_cap(t_cap)
    if type(cpf_load_enemy_danger) == "function" then
      race._union = nil   -- the REACH union copy is gone
      if win then cpf_load_enemy_danger(win[1], win[2], win[3], win[4])
      else cpf_load_enemy_danger(0, 0, 0, nil) end
    end
    local gx, gy, kind = mx, my, "target"
    if blocked or tank_speed(mx, my) <= 0 then
      gx, gy, kind = nil, nil, "nb"
      for gi = 2, #goals do
        local qx, qy = goals[gi][1], goals[gi][2]
        if not (qx == mx and qy == my) and tank_speed(qx, qy) > 0 then
          gx, gy = qx, qy
          break
        end
      end
      if gx == smx and gy == smy then race.last_reached = "nb"; return nil, true end
    end
    local cost = gx and cpf_cost_to(smx, smy, gx, gy, 0, 0, 0, 0, C.TANK_FULL_ARMOUR or 40,
                                    nil, 1, cap, true)
    race.last_reached = kind
    if cost and cost < 1e29 then return cpf_trace_last_search(gx, gy), true end
    race.last_reached = "nb"
    for gi = 2, #goals do
      local gx, gy = goals[gi][1], goals[gi][2]
      local dup = (gx == mx and gy == my)
                  or (gi > 2 and gx == goals[2][1] and gy == goals[2][2])
                  or tank_speed(gx, gy) <= 0
      if not dup then
        if gx == smx and gy == smy then return nil, true end
        local p = cpf_trace_last_search(gx, gy)
        if p and #p >= 4 then return p, true end
      end
    end
    -- Nothing near the target closed: cut by the cap (or no way there).
    race.last_reached = "best"
    local bx, by = cpf_last_search_best()
    if bx and not (bx == smx and by == smy) then
      path = cpf_trace_last_search(bx, by)
      if path and #path < 4 then path = nil end
    end
    if not path then race.last_reached = "none" end
    return path, cap == nil
  end
  if type(cpf_cost_to) == "function" then
    for gi = 1, #goals do
      local gx, gy = goals[gi][1], goals[gi][2]
      local dup = gi > 1 and ((gx == mx and gy == my)
                              or (gi > 2 and gx == goals[2][1] and gy == goals[2][2])
                              or tank_speed(gx, gy) <= 0)
      if not dup then
        if gx == smx and gy == smy then return nil end
        local cost = cpf_cost_to(smx, smy, gx, gy, 0, 0, 0, 0, C.TANK_FULL_ARMOUR or 40, nil, 1)
        if cost and cost < 1e29 then path = cpf_trace_last_search(gx, gy); break end
      end
    end
  end
  return path, true
end

function race.drive_nodes(ex, ey, path, t_cap)
  local nodes = { { ex, ey, 0 } }
  if not path or #path < 4 then return nodes end
  local smx, smy = math.floor(ex), math.floor(ey)
  local x, y, t = ex, ey, 0
  local cmx, cmy = smx, smy
  for i = 3, #path, 2 do
    local spd = tank_speed(cmx, cmy)
    if spd <= 0 then break end
    local nx, ny = path[i] + 0.5, path[i + 1] + 0.5
    if tank_speed(path[i], path[i + 1]) <= 0 then break end
    local ddx, ddy = nx - x, ny - y
    t = t + math.sqrt(ddx * ddx + ddy * ddy) * 256 / spd
    x, y, cmx, cmy = nx, ny, path[i], path[i + 1]
    nodes[#nodes + 1] = { x, y, t }
    -- t_cap (BUILDER_TRIP_RACE_FAST): the trip ends by then; drive_at
    -- never looks past the first node at or after it.
    if t_cap and t >= t_cap then break end
  end
  return nodes
end

function race.enemy_drive(ex, ey, mx, my, t_cap)
  return race.drive_nodes(ex, ey, (race.drive_path(ex, ey, mx, my)), t_cap)
end

-- The enemy's place at tick t on its drive.
local function drive_at(nodes, t)
  local n = #nodes
  if t <= 0 or n == 1 then return nodes[1][1], nodes[1][2] end
  for i = 2, n do
    local b = nodes[i]
    if t <= b[3] then
      local a = nodes[i - 1]
      local f = (b[3] > a[3]) and (t - a[3]) / (b[3] - a[3]) or 1
      return a[1] + (b[1] - a[1]) * f, a[2] + (b[2] - a[2]) * f
    end
  end
  return nodes[n][1], nodes[n][2]
end
race.drive_at = drive_at

-- Our shells in flight this tick as { x, y, ux, uy } (wu, unit direction).
-- FRIENDLY-labelled shells, and NEUTRAL-labelled ones whose nearest muzzle
-- on the back-ray is a live friendly / allied pill (the engine labels every
-- pill's shell NEUTRAL; geometry as perception.shell_source_class).
function race.our_shells(world, info)
  local list = {}
  local OS = _G.OBJECT_SHOT or 1
  local maxr = (C.SHELL_MAX_STEPS or 64) * (C.SHELL_SPEED or 32)
  local slop = C.PILL_SRC_ORIGIN_SLOP_WU or 384
  local slop2 = slop * slop
  local U = require("util")
  for _, ob in ipairs(info and info.objects or {}) do
    if ob.type == OS and (ob.info == 0 or ob.info == 2) then
      local ux = U.bsin(ob.direction or 0) / 128
      local uy = -U.bcos(ob.direction or 0) / 128
      local ours = ob.info == 0
      if not ours then
        -- The muzzle is the live pill closest to the back-ray (smallest
        -- miss), then the nearer one, then the lower id. Not perception's
        -- nearest-first: two pills side by side (g066 #13 and #10) can be the
        -- same distance back, and the one on the line fired.
        local best_m, best_t, best_id, best_owner
        for pid, p in pairs(world and world.pills or {}) do
          if (p.health or 0) > 0 and not p.in_tank and p.mx and p.my then
            local dx = p.mx * 256 + 128 - ob.x
            local dy = p.my * 256 + 128 - ob.y
            local t = -(dx * ux + dy * uy)
            if t >= 0 and t <= maxr then
              local px, py = dx + t * ux, dy + t * uy
              local m = px * px + py * py
              if m <= slop2
                 and (not best_m or m < best_m
                      or (m == best_m and (t < best_t or (t == best_t and pid < best_id)))) then
                best_m, best_t, best_id, best_owner = m, t, pid, p.owner
              end
            end
          end
        end
        ours = best_owner == "friendly" or best_owner == "allied"
      end
      if ours then list[#list + 1] = { ob.x, ob.y, ux, uy } end
    end
  end
  return list
end

-- The push for enemy e (list entry): pushed spot (tiles), push length, shell
-- count.
function race.push(e, shells)
  local near = (C.BUILDER_TRIP_PUSH_NEAR_TILES or 1) * 256
  local near2 = near * near
  local maxr = (C.SHELL_MAX_STEPS or 64) * (C.SHELL_SPEED or 32)
  local ewx, ewy = e.wx * 256, e.wy * 256
  local n, sx, sy = 0, 0, 0
  for i = 1, #shells do
    local s = shells[i]
    local dx, dy = ewx - s[1], ewy - s[2]
    local t = dx * s[3] + dy * s[4]               -- ahead of the shell
    if t >= 0 and t <= maxr then
      local px, py = dx - t * s[3], dy - t * s[4]
      if px * px + py * py <= near2 then
        n = n + 1
        sx, sy = sx + s[3], sy + s[4]
      end
    end
  end
  if n == 0 then return e.wx, e.wy, 0, 0 end
  local m = math.sqrt(sx * sx + sy * sy)
  if m < 1e-9 then return e.wx, e.wy, 0, n end
  local per = C.BUILDER_TRIP_PUSH_PER_SHELL or 0.5
  local dist = math.min(C.BUILDER_TRIP_PUSH_MAX or 2, per * n)
  local ux, uy = sx / m, sy / m
  -- A spot it cannot drive on: back toward the tank, PUSH_PER_SHELL a time.
  local d = dist
  while d > 0 do
    local x, y = e.wx + ux * d, e.wy + uy * d
    if tank_speed(math.floor(x), math.floor(y)) > 0 then return x, y, d, n end
    d = d - per
    if d < 1e-9 then break end
  end
  return e.wx, e.wy, 0, n
end

-- C.BUILDER_TRIP_RACE_FAST (Andrew, 2026-12-10): three CPU cuts, no
-- verdict change by design.
--   * Skip: an enemy whose (pushed) start is, for every trip tile, more
--     than gun range + v_max x tick away from the tile's centre cannot be
--     in range of any tile at its tick (it drives at most v_max, the top
--     of C.MAP_SPEED, on any square): 0 danger, no A*. Exact.
--   * Cap: the drive is traced only up to the trip's last tick T.
--     cpf_cost_to has a node budget only (no cost or time cut-off, one goal
--     square), so the A* itself is not cut: that needs a C change.
--   * Cache: each (enemy, target, our square) keeps its pushed start and
--     A* path for C.BUILDER_TRIP_RACE_CACHE_TICKS brain ticks; the enemy's
--     moves and new shells inside that window are not seen. A later call
--     with a longer trip (T past the traced cap) traces the kept path
--     again (no new A*).
function race.vmax()
  local v = 0
  for _, s in pairs(C.MAP_SPEED or C.TERRAIN_SPEED or {}) do
    if type(s) == "number" and s > v then v = s end
  end
  return v
end

-- true = the enemy at (px, py) (tiles) cannot reach gun range of any trip
-- tile by that tile's tick at speed vmax (wu/tick).
function race.far(px, py, tiles, gun, vmax, margin)
  margin = margin or 0   -- C.TRIP_RACE_LAND_TIME: the margin is drive time too
  for k = 1, #tiles do
    local tl = tiles[k]
    local dx, dy = tl[1] + 0.5 - px, tl[2] + 0.5 - py
    if math.sqrt(dx * dx + dy * dy) - gun <= vmax * (tl[3] + margin) / 256 then return false end
  end
  return true
end

-- The drive cache table; entries older than CACHE_TICKS are dropped once
-- per window.
function race.drive_cache(state, now)
  if not state then return {} end
  local c = state._btr_drive
  local win = C.BUILDER_TRIP_RACE_CACHE_TICKS or 50
  if not c or now < c._sweep or now - c._sweep >= win then
    local old = c
    c = { _sweep = now }
    if old then
      for k, v in pairs(old) do
        if k ~= "_sweep" and now >= v.tick and now - v.tick < win then c[k] = v end
      end
    end
    state._btr_drive = c
  end
  return c
end

-- The race for a send from our tank to (mx, my). Returns { refuse, danger,
-- nd, nt, e, push, shells, us } for the worst enemy, or nil (no enemy).
-- Debug log (BRAIN_DEBUG_MODE only), once per new A*:
-- BUILDER_TRIP_RACE_PATH t= enemy=pN start=(x,y) pushed=(x,y) target=(x,y)
--   cap= reached=target|nb|best|none danger=nd/nt
--   path=x,y@tick;...   (the drive's squares, tick of arrival)
--   trip=x,y@tick:0|1;... (the builder's squares; 1 = in the enemy's shot)
--   grid=x0,y0,size:v,v,... (the enemy-view danger window, row-major)
function race.log_path(world, now, e, ce, px, py, mx, my, T, tiles, gun2, nd, nt)
  local full = race.drive_nodes(px, py, ce.path or nil, nil)
  local nodes = ce.nodes or full
  local ps = {}
  for k = 1, #full do
    local n = full[k]
    ps[#ps + 1] = string.format("%d,%d@%d", math.floor(n[1]), math.floor(n[2]), math.floor(n[3] + 0.5))
  end
  local ts = {}
  for k = 1, #tiles do
    local tl = tiles[k]
    local ex, ey = drive_at(nodes, tl[3])
    local dx, dy = tl[1] + 0.5 - ex, tl[2] + 0.5 - ey
    local hit = dx * dx + dy * dy <= gun2
                and race.shot_clear(world, math.floor(ex * 256), math.floor(ey * 256),
                                    tl[1] * 256 + 128, tl[2] * 256 + 128)
    ts[#ts + 1] = string.format("%d,%d@%d:%d", tl[1], tl[2], math.floor(tl[3] + 0.5), hit and 1 or 0)
  end
  local gs = "none"
  local w = ce.win
  if w then
    local v = {}
    for k = 1, w[3] * w[3] do v[k] = tostring(math.floor((w[4][k] or 0) + 0.5)) end
    gs = string.format("%d,%d,%d:%s", w[1], w[2], w[3], table.concat(v, ","))
  end
  local cap = race.cost_cap(T)
  print2(string.format(
    "BUILDER_TRIP_RACE_PATH t=%d enemy=p%s start=(%.1f,%.1f) pushed=(%.1f,%.1f) target=(%d,%d) cap=%s reached=%s danger=%d/%d path=%s trip=%s grid=%s",
    now or 0, tostring(e.pn), e.wx or px, e.wy or py, px, py, mx, my, cap and string.format("%.0f", cap) or "nil",
    tostring(ce.reached), nd, nt, table.concat(ps, ";"), table.concat(ts, ";"), gs))
end

-- ── C.BUILDER_TRIP_RACE_REACH (Andrew, 2026-12-10) ───────────────────────
-- Worst case: each enemy drives only to shoot the builder. In place of one
-- A* path to the target:
--   * Samples: the builder's square at +SAMPLE_TICKS, +2 x SAMPLE_TICKS ...
--     brain ticks along the trip (walk out, build, walk back; the square he
--     is on at that tick), plus the build square at the end of the build.
--   * Per enemy ONE flood (cpf_reach_flood) from its pushed start square:
--     every square it can drive to by the trip's last tick, with its
--     arrival tick. Enemy view: danger from our green and live neutral
--     pills, none from pills we see as red, no mines, no overlay; danger
--     only adds cost (the cheapest way wins), it never closes a square.
--     The danger grid is the union of ENEMY_GRID x ENEMY_GRID windows, one
--     centred on each enemy start and one on each sample square; squares
--     outside the union have 0 danger and are still searched.
--   * A sample is danger when a reached square with arrival tick <= the
--     sample's tick lies within C.BUILDER_TRIP_GUN_TILES of the sample
--     square (centres) and race.shot_clear says its shell reaches it. The
--     shooter is the earliest such square (then the nearer one).
--   * danger = danger samples / samples, the worst enemy; send when
--     danger <= C.BUILDER_TRIP_RACE_MAX_DANGER.
-- The push-back, the far skip (on the samples) and the 1 s drive cache
-- (key: enemy, target, our square) are as for FAST.
-- Two more 1 s caches (CACHE_TICKS, Andrew 2026-12-10), both rebuilt only
-- when a check asks and the copy is stale; no rebuild on a timer:
--   * Shooters: per drive-cache entry (one enemy's flood), keyed by sample
--     square and tick. A new flood of that entry empties it.
--   * Danger windows (race._union): the loaded union and its centres. A
--     check that needs a flood reloads only when the centres differ, the
--     copy is 1 s old, or another load (race.drive_path) replaced it.
-- race.nocache = true (tests) turns both off.
-- Debug log (BRAIN_DEBUG_MODE), once per new flood:
-- BUILDER_TRIP_RACE_REACH t= enemy=pN start=(x,y) pushed=(x,y)
--   target=(x,y) cap= danger=nd/ns union= reached= flood_us= win_us=
--   samples=x,y@tick:0|1;...  shooters=sx,sy@tick>x,y@arrival;...
--   reach=x,y@arrival;...  (every reached square)

-- The samples { {mx, my, tick}, ... } of a trip timeline (race.timeline):
-- the square at each multiple of step up to the last tile's tick, then
-- the build square at the end of the build.
function race.samples(tiles, mx, my, step)
  local out = {}
  local n = #tiles
  if n == 0 then return out end
  local T = tiles[n][3]
  local t_build
  for k = 1, n do
    if tiles[k][1] == mx and tiles[k][2] == my then t_build = tiles[k][3] end
  end
  step = (step and step > 0) and step or 50
  local k = 1
  local s = step
  while s <= T do
    while k < n and tiles[k + 1][3] <= s do k = k + 1 end
    local tl = tiles[k]
    out[#out + 1] = { tl[1], tl[2], s }
    s = s + step
  end
  if t_build then out[#out + 1] = { mx, my, t_build } end
  return out
end

-- Our green and live neutral pills (they shoot the enemy) and the pills we
-- see as red (they shield it), as gh_threat.enemy_view_window takes them.
function race.pill_lists(world)
  local L = { px = {}, py = {}, pa = {}, ph = {}, n = 0, ox = {}, oy = {}, on = 0 }
  for _, pm in pairs((world and world.pills) or {}) do
    local hp = pm.health or 0
    if hp > 0 then
      if pm.owner == "friendly" or pm.owner == "neutral" then
        L.n = L.n + 1
        L.px[L.n], L.py[L.n], L.pa[L.n], L.ph[L.n] = pm.mx, pm.my, pm.anger or 0, hp
      elseif pm.owner == "hostile" then
        L.on = L.on + 1
        L.ox[L.on], L.oy[L.on] = pm.mx, pm.my
      end
    end
  end
  return L
end

-- Load the union of ENEMY_GRID windows centred on the squares in centres
-- ({ {x, y}, ... }) into the C enemy-view grid. Returns the union's square
-- count (0 = no gh_threat / no binding: no danger loaded).
function race.load_union(world, centres)
  local size = C.BUILDER_TRIP_RACE_ENEMY_GRID or 15
  local half = math.floor(size / 2)
  local g = rawget(_G, "gh_threat")
  if type(cpf_load_enemy_danger) ~= "function" then return 0 end
  cpf_load_enemy_danger(0, 0, 0, nil)
  if type(g) ~= "table" or type(g.enemy_view_window) ~= "function" then return 0 end
  local L = race.pill_lists(world)
  local seen, cover, added = {}, {}, 0
  local nu = 0
  for i = 1, #centres do
    local cx, cy = centres[i][1], centres[i][2]
    local ck = cy * 256 + cx
    if not seen[ck] then
      seen[ck] = true
      local x0, y0 = cx - half, cy - half
      local ok, vals = pcall(g.enemy_view_window, x0, y0, size, L.px, L.py, L.pa, L.ph, L.n,
                             L.ox, L.oy, L.on, C.PILL_DANGER_MULT or 1.0,
                             C.PILL_DANGER_LIVE_TERRAIN == true,
                             C.CROSSFIRE_MULTIPLIER_ENABLED == true)
      if ok and type(vals) == "table" then
        cpf_load_enemy_danger(x0, y0, size, vals, added > 0)
        added = added + 1
        for wy = y0, y0 + size - 1 do
          for wx = x0, x0 + size - 1 do
            if wx >= 0 and wx <= 255 and wy >= 0 and wy <= 255 then
              local q = wy * 256 + wx
              if not cover[q] then cover[q] = true; nu = nu + 1 end
            end
          end
        end
      end
    end
  end
  return nu
end

-- C.TRIP_RACE_LAND_TIME: the engine turn (tank.c tankTurn) of need
-- bradians at turn rate rate: the first 6 ticks at rate / 8, then rate.
local function turn_ticks(need, rate)
  if need <= 0 then return 0 end
  if rate <= 0 then return math.huge end
  if need <= 0.75 * rate then return 8 * need / rate end
  return 6 + (need - 0.75 * rate) / rate
end
race.turn_ticks = turn_ticks

-- mapGetTurnRate (bolo_map.h MAP_TURN_T*) by brain terrain type; a pill or
-- base square (no drive) is not a firing square anyway.
local TURN_RATE = { [C.T_GRASS or 7] = 1, [C.T_ROAD or 4] = 1, [C.T_FOREST or 5] = 0.5,
                    [C.T_SWAMP or 2] = 0.25, [C.T_CRATER or 3] = 0.25,
                    [C.T_RUBBLE or 6] = 0.25, [C.T_RIVER or 1] = 0.25,
                    [C.T_BOAT or 9] = 1, [C.T_DEEPSEA or 10] = 0.5 }

-- C.TRIP_RACE_LAND_TIME: T_land for a shot from square (fx, fy), reached
-- at drive tick a, at square (sx, sy) by a tank heading dir (bradians, 0 =
-- north, clockwise; nil = unknown: no turn). See the constants.lua note.
function race.land_tick(a, fx, fy, sx, sy, dir)
  local dx, dy = sx - fx, sy - fy
  local d = math.sqrt(dx * dx + dy * dy)
  local tt = 0
  if dir and d > 0 then
    local brg = math.atan2(dx, -dy) * 128 / math.pi
    local diff = math.abs((dir - brg + 128) % 256 - 128)
    local tol = math.atan(0.5625 / d) * 128 / math.pi   -- R_hit 144 wu
    local need = diff - tol
    if need > 0 then
      local tp = ttype(fx, fy)
      tt = turn_ticks(need, (tp and TURN_RATE[tp]) or 1)
    end
  end
  return math.max(a, tt) + 8 * d
end

-- The shooter for sample sm ({x, y, tick}) from flood reach ({[y*256+x] =
-- arrival}): x, y, arrival of the earliest reached square (then the
-- nearer) within gun range with a clear shot; nil = none.
-- C.TRIP_RACE_LAND_TIME (dir = the enemy's heading, margin = M): the
-- square with the earliest T_land (then the nearer) within gun range with
-- a clear shot and T_land - M <= the sample tick; returns x, y, arrival,
-- T_land.
function race.shooter(world, reach, sm, gun, land, dir, margin)
  local sx, sy, st = sm[1], sm[2], sm[3]
  if land then
    local g = math.floor(gun)
    local gun2 = gun * gun
    local lim = st + (margin or 0)
    local cand = {}
    for dy = -g, g do
      for dx = -g, g do
        local d2 = dx * dx + dy * dy
        if d2 <= gun2 then
          local x, y = sx + dx, sy + dy
          if x >= 0 and x <= 255 and y >= 0 and y <= 255 then
            local a = reach[y * 256 + x]
            if a and a <= lim then
              local L = race.land_tick(a, x, y, sx, sy, dir)
              if L <= lim then cand[#cand + 1] = { x, y, a, d2, L } end
            end
          end
        end
      end
    end
    table.sort(cand, function(p, q)
      if p[5] ~= q[5] then return p[5] < q[5] end
      if p[4] ~= q[4] then return p[4] < q[4] end
      if p[2] ~= q[2] then return p[2] < q[2] end
      return p[1] < q[1]
    end)
    for i = 1, #cand do
      local c = cand[i]
      if race.shot_clear(world, c[1] * 256 + 128, c[2] * 256 + 128,
                         sx * 256 + 128, sy * 256 + 128) then
        return c[1], c[2], c[3], c[5]
      end
    end
    return nil
  end
  local g = math.floor(gun)
  local gun2 = gun * gun
  local cand = {}
  for dy = -g, g do
    for dx = -g, g do
      local d2 = dx * dx + dy * dy
      if d2 <= gun2 then
        local x, y = sx + dx, sy + dy
        if x >= 0 and x <= 255 and y >= 0 and y <= 255 then
          local a = reach[y * 256 + x]
          if a and a <= st then cand[#cand + 1] = { x, y, a, d2 } end
        end
      end
    end
  end
  table.sort(cand, function(p, q)
    if p[3] ~= q[3] then return p[3] < q[3] end
    if p[4] ~= q[4] then return p[4] < q[4] end
    if p[2] ~= q[2] then return p[2] < q[2] end
    return p[1] < q[1]
  end)
  for i = 1, #cand do
    local c = cand[i]
    if race.shot_clear(world, c[1] * 256 + 128, c[2] * 256 + 128,
                       sx * 256 + 128, sy * 256 + 128) then
      return c[1], c[2], c[3]
    end
  end
  return nil
end

function race.log_reach(now, e, ce, mx, my, T, samples, hits, nd)
  local ss, hs = {}, {}
  for k = 1, #samples do
    local sm = samples[k]
    local h = hits[k]
    ss[#ss + 1] = string.format("%d,%d@%d:%d", sm[1], sm[2], math.floor(sm[3] + 0.5), h and 1 or 0)
    if h then
      hs[#hs + 1] = string.format("%d,%d@%d>%d,%d@%d%s", sm[1], sm[2], math.floor(sm[3] + 0.5),
                                  h[1], h[2], math.floor(h[3] + 0.5),
                                  h[4] and string.format("/L=%d", math.floor(h[4] + 0.5)) or "")
    end
  end
  local rs = {}
  local keys = {}
  for q in pairs(ce.reach or {}) do keys[#keys + 1] = q end
  table.sort(keys)
  for i = 1, #keys do
    local q = keys[i]
    rs[#rs + 1] = string.format("%d,%d@%d", q % 256, math.floor(q / 256), math.floor(ce.reach[q] + 0.5))
  end
  print2(string.format(
    "BUILDER_TRIP_RACE_REACH t=%d enemy=p%s start=(%.1f,%.1f) pushed=(%.1f,%.1f) target=(%d,%d) cap=%d%s danger=%d/%d union=%d reached=%d flood_us=%d win_us=%d samples=%s shooters=%s reach=%s",
    now or 0, tostring(e.pn), e.wx or ce.px, e.wy or ce.py, ce.px, ce.py, mx, my, math.floor((ce.t_flood or T) + 0.5),
    C.TRIP_RACE_LAND_TIME and string.format(" land=M%g dir=%s", ce.margin or C.TRIP_RACE_LAND_MARGIN or 0,
                                            e.dir and string.format("%.0f", e.dir) or "nil") or "",
    nd, #samples, ce.union or 0, ce.reach_n or 0, math.floor((ce.flood_us or 0) + 0.5),
    math.floor((ce.win_us or 0) + 0.5), table.concat(ss, ";"),
    #hs > 0 and table.concat(hs, ";") or "none", table.concat(rs, ";")))
end

-- tiles (optional, C.TRIP_RACE_PROJECT_NAV): the trip timeline to race
-- instead of race.timeline (the walk back to the moving tank).
function race.eval_reach(state, world, info, list, mx, my, tiles)
  local clock = _G.clock_us
  local t0 = clock and clock()
  world = world or {}
  local sx, sy = info.tankx / 256, info.tanky / 256
  tiles = tiles or race.timeline(info, sx, sy, mx, my)
  local samples = race.samples(tiles, mx, my, C.BUILDER_TRIP_RACE_SAMPLE_TICKS or 50)
  local ns = #samples
  local T = 0
  for k = 1, ns do if samples[k][3] > T then T = samples[k][3] end end
  local shells = race.our_shells(world, info)
  local gun = C.BUILDER_TRIP_GUN_TILES or 7
  local vmax = race.vmax()
  local now = state and state.tick or 0
  local cache = race.drive_cache(state, now)
  local win_ticks = C.BUILDER_TRIP_RACE_CACHE_TICKS or 50
  -- C.TRIP_RACE_LAND_TIME: the flood runs to the last sample plus the
  -- margin (a shot that lands within the margin counts).
  local land = C.TRIP_RACE_LAND_TIME and true or false
  -- The margin and the danger limit are per enemy (race_terms: his
  -- dossier step; the plain knobs with C.DOSSIER_SNIPER off).
  local short, plain = short_send(state, info, mx, my), plain_send(state, mx, my)
  local kbase = (my * 256 + mx) * 65536
                + bit.rshift(info.tanky, 8) * 256 + bit.rshift(info.tankx, 8)
  local can_flood = type(cpf_reach_flood) == "function"
  local speed = C.MAP_SPEED or C.TERRAIN_SPEED or {}
  local n_skip, n_reuse, n_flood = 0, 0, 0
  -- Pass 1: pushed starts (cached), the far skip, which enemies need a flood.
  local rows, need = {}, false
  for i = 1, #list do
    local e = list[i]
    local key = (tonumber(e.pn) or 0) * 4294967296 + kbase
    local ce = cache[key]
    if ce and now >= ce.tick and now - ce.tick < win_ticks then
      n_reuse = n_reuse + 1
    else
      local qx, qy, qd, qn = race.push(e, shells)
      ce = { tick = now, px = qx, py = qy, pushd = qd, pn = qn }
      cache[key] = ce
    end
    local lim, margin, step = race_terms(state, e.pn, land, short, plain)
    local Tf = T + margin
    local far = race.far(ce.px, ce.py, samples, gun, vmax, margin)
    local fresh = not far and can_flood and (ce.reach == nil or (ce.t_flood or -1) < Tf)
    if fresh then need = true end
    rows[i] = { e = e, ce = ce, far = far, fresh = fresh,
                lim = lim, margin = margin, step = step, Tf = Tf }
  end
  -- The danger union: once per evaluation, only when a flood runs.
  local union, win_us = 0, 0
  if need then
    local w0 = clock and clock()
    local centres = {}
    for i = 1, #rows do
      if not rows[i].far then
        centres[#centres + 1] = { math.floor(rows[i].ce.px), math.floor(rows[i].ce.py) }
      end
    end
    for k = 1, ns do centres[#centres + 1] = { samples[k][1], samples[k][2] } end
    local ck = {}
    for i = 1, #centres do ck[i] = centres[i][2] * 256 + centres[i][1] end
    ck = table.concat(ck, ",")
    local u = race._union
    if not race.nocache and u and u.state == state and u.key == ck
       and now >= u.tick and now - u.tick < win_ticks then
      union = u.n
    else
      union = race.load_union(world, centres)
      race._union = { state = state, key = ck, tick = now, n = union }
    end
    win_us = w0 and (clock() - w0) or 0
  end
  local best, block
  for i = 1, #rows do
    local r = rows[i]
    local e, ce, margin, Tf = r.e, r.ce, r.margin, r.Tf
    ce.margin = margin
    local nd, hits = 0, {}
    if r.far then
      n_skip = n_skip + 1
    elseif can_flood then
      if r.fresh then
        local f0 = clock and clock()
        if not block then
          -- Live pills (any owner): no tank drives onto a pill square.
          block = {}
          for _, pm in pairs((world and world.pills) or {}) do
            if (pm.health or 0) > 0 and pm.mx then block[#block + 1] = pm.my * 256 + pm.mx end
          end
        end
        ce.reach, ce.reach_n = cpf_reach_flood(math.floor(ce.px), math.floor(ce.py), Tf, speed, block,
                                               C.TRIP_RACE_REACH_TIME_ORDER and true or false)
        ce.flood_us = f0 and (clock() - f0) or 0
        ce.shoot = nil   -- a new flood: its shooters are stale
        ce.win_us, ce.union, ce.t_flood = win_us, union, Tf
        n_flood = n_flood + 1
      end
      local sc = ce.shoot
      if not sc then sc = {}; ce.shoot = sc end
      for k = 1, ns do
        local sm = samples[k]
        local key = (math.floor(sm[3] + 0.5) * 256 + sm[2]) * 256 + sm[1]
        local c = not race.nocache and sc[key]
        local hx, hy, ha, hl
        if c and now >= c.tick and now - c.tick < win_ticks and c.land == land and c.margin == margin then
          hx, hy, ha, hl = c[1], c[2], c[3], c[4]
        else
          hx, hy, ha, hl = race.shooter(world, ce.reach, sm, gun, land, e.dir, margin)
          sc[key] = { hx or false, hy, ha, hl, tick = now, land = land, margin = margin }
        end
        if hx then
          nd = nd + 1
          hits[k] = { hx, hy, ha, hl }
        end
      end
      if BRAIN_DEBUG_MODE then
        if r.fresh then race.log_reach(now, e, ce, mx, my, T, samples, hits, nd) end
      end
    end
    local danger = ns > 0 and nd / ns or 0
    if worse(danger, r.lim, best) then
      best = { danger = danger, nd = nd, nt = ns, e = e, push = ce.pushd, shells = ce.pn, hits = hits,
               lim = r.lim, margin = margin, step = r.step }
    end
  end
  if not best then return nil end
  best.skip, best.reuse, best.astar = n_skip, n_reuse, n_flood
  best.refuse = best.danger > best.lim
  best.us = t0 and (clock() - t0) or nil
  return best
end

function race.eval(state, world, info, list, mx, my, tiles)
  if C.BUILDER_TRIP_RACE_REACH then return race.eval_reach(state, world, info, list, mx, my, tiles) end
  local t0 = _G.clock_us and _G.clock_us()
  world = world or {}
  local sx, sy = info.tankx / 256, info.tanky / 256
  local tiles = race.timeline(info, sx, sy, mx, my)
  local nt = #tiles
  local shells = race.our_shells(world, info)
  local gun = C.BUILDER_TRIP_GUN_TILES or 7
  local gun2 = gun * gun
  local fast = C.BUILDER_TRIP_RACE_FAST
  local T, vmax, cache, now, kbase, win, blocked
  local n_skip, n_reuse, n_astar = 0, 0, 0
  if fast then
    T = 0
    for k = 1, nt do if tiles[k][3] > T then T = tiles[k][3] end end
    vmax = race.vmax()
    now = state and state.tick or 0
    cache = race.drive_cache(state, now)
    kbase = (my * 256 + mx) * 65536
            + bit.rshift(info.tanky, 8) * 256 + bit.rshift(info.tankx, 8)
  end
  local best
  for i = 1, #list do
    local e = list[i]
    local px, py, pushd, pn, nodes, ce
    local fresh = false
    if fast then
      -- One entry per (enemy, target, our square) for CACHE_TICKS: the
      -- pushed start and its drive. The danger count reruns every call.
      local key = (tonumber(e.pn) or 0) * 4294967296 + kbase
      ce = cache[key]
      if ce and now >= ce.tick and now - ce.tick < (C.BUILDER_TRIP_RACE_CACHE_TICKS or 50) then
        n_reuse = n_reuse + 1
      else
        local qx, qy, qd, qn = race.push(e, shells)
        ce = { tick = now, px = qx, py = qy, pushd = qd, pn = qn }
        cache[key] = ce
      end
      px, py, pushd, pn = ce.px, ce.py, ce.pushd, ce.pn
      if race.far(px, py, tiles, gun, vmax) then
        n_skip = n_skip + 1
        nodes = false
      else
        -- A path the cap cut short is good only up to the trip length it
        -- was searched for: a longer trip searches again.
        if ce.path == nil or (not ce.complete and ce.t_search < T) then
          -- The enemy-view window: once per evaluation, kept with the entry.
          if win == nil then win = race.enemy_window(world, mx, my) end
          if blocked == nil then blocked = race.pill_on(world, mx, my) end
          ce.win = win
          local p, complete = race.drive_path(px, py, mx, my, T, win or nil, blocked)
          ce.path, ce.complete, ce.t_search = p or false, complete, T
          ce.nodes = nil
          ce.reached = race.last_reached
          fresh = true
          n_astar = n_astar + 1
        end
        if not ce.nodes or ce.t_cap < T then
          -- A longer trip (our tank moved inside its square): trace the
          -- kept path again, no new A*.
          ce.nodes = race.drive_nodes(px, py, ce.path or nil, T)
          ce.t_cap = T
        end
        nodes = ce.nodes
      end
    else
      px, py, pushd, pn = race.push(e, shells)
      nodes = race.enemy_drive(px, py, mx, my)
    end
    local nd = 0
    for k = 1, nodes and nt or 0 do
      local tl = tiles[k]
      local bx, by = tl[1] + 0.5, tl[2] + 0.5
      local ex, ey = drive_at(nodes, tl[3])
      local dx, dy = bx - ex, by - ey
      if dx * dx + dy * dy <= gun2
         and race.shot_clear(world, math.floor(ex * 256), math.floor(ey * 256),
                             tl[1] * 256 + 128, tl[2] * 256 + 128) then
        nd = nd + 1
      end
    end
    local danger = nt > 0 and nd / nt or 0
    if BRAIN_DEBUG_MODE then
      if fresh then race.log_path(world, now, e, ce, px, py, mx, my, T, tiles, gun2, nd, nt) end
    end
    local lim, _, step = race_terms(state, e.pn, false, short_send(state, info, mx, my),
                                    plain_send(state, mx, my))
    if worse(danger, lim, best) then
      best = { danger = danger, nd = nd, nt = nt, e = e, push = pushd, shells = pn,
               lim = lim, step = step }
    end
  end
  if not best then return nil end
  if fast then best.skip, best.reuse, best.astar = n_skip, n_reuse, n_astar end
  best.refuse = best.danger > best.lim
  best.us = t0 and (_G.clock_us() - t0) or nil
  return best
end

-- =========================================================================
-- C.TRIP_RACE_PROJECT_NAV: the walk back to the moving tank.
--
-- race.timeline walks the builder back to where our tank stood at the send.
-- The tank drives on along its nav path while he is out. proj projects the
-- tank along that path (state.pf.path_chain) at C.MAP_SPEED, the race's
-- drive speed, and walks him back to it as lgm.c lgmReturn does: each tick
-- he turns to the tank's place and steps his square's man speed. At the
-- send two plans are raced (M.trip): the current nav, and the meet plan (the
-- tank drives at him). While he is out the trip is raced again
-- (M.trip_update); unsafe => the meet plan, which goals.lua Override 0c
-- drives as a rescue_lgm goal.
-- =========================================================================
local proj = {}
race.proj = proj

-- A square the man cannot step onto: man speed 0 (C.MAN_SPEED: deep sea,
-- building, river, half building, pillbox) or off the map.
local function man_blocked(mx, my)
  local tt = ttype(mx, my)
  if not tt then return true end
  local s = C.MAN_SPEED and C.MAN_SPEED[tt]
  return s ~= nil and s <= 0
end

-- A square the tank cannot drive onto: no map speed, off the map, or deep
-- sea when it is not in a boat (it would drown).
local function tank_blocked(mx, my, inboat)
  local tt = ttype(mx, my)
  if not tt then return true end
  if tt == C.T_DEEPSEA and not inboat then return true end
  return tank_speed(mx, my) <= 0
end
proj.man_blocked, proj.tank_blocked = man_blocked, tank_blocked

-- The nav chain steering drives, snapped to the tank as danger.our_track
-- does (nearest waypoint within BUILDER_POOL_RETURN_PREDICT_ROUTE_SNAP; the
-- drive starts after the tank's own square). nil: no chain, the tank is off
-- it, or C.BUILDER_SEND_NAV_LOCK_GUARD and the chain is for another goal.
function proj.chain(state, info)
  local pf = state and state.pf
  local chain = pf and pf.path_chain
  local nwp = chain and math.floor(#chain / 2) or 0
  if nwp < 1 then return nil end
  if C.BUILDER_SEND_NAV_LOCK_GUARD and pf.chain_goal_kind then
    local sg = state.goal
    if not sg or sg.kind ~= pf.chain_goal_kind or sg.target_id ~= pf.chain_goal_tid then
      return nil
    end
  end
  local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  local best_i, best_d = nil, math.huge
  for i = 1, nwp do
    local dx, dy = chain[2 * i - 1] - tmx, chain[2 * i] - tmy
    local d = dx * dx + dy * dy
    if d < best_d then best_d, best_i = d, i end
  end
  local snap = C.BUILDER_POOL_RETURN_PREDICT_ROUTE_SNAP or 2
  if best_d > snap * snap then return nil end
  local first = (best_d == 0) and best_i + 1 or best_i
  if first > nwp then return nil end
  return chain, first, nwp
end

-- The tank's projected drive: nodes { x, y, t } (tiles; t = ticks from
-- now) from where it stands along the nav chain to each waypoint's centre,
-- at the C.MAP_SPEED of the square it leaves (of the next one when that is
-- 0); it stands at the last node after. Returns nodes, t_end, has_nav. No
-- chain: one node (it stands), t_end = 0.
function proj.route(state, info)
  local sx, sy = info.tankx / 256, info.tanky / 256
  local nodes = { { sx, sy, 0 } }
  local chain, first, nwp = proj.chain(state, info)
  if not chain then return nodes, 0, false end
  local x, y, t = sx, sy, 0
  for i = first, nwp do
    local cx, cy = chain[2 * i - 1], chain[2 * i]
    local nx, ny = cx + 0.5, cy + 0.5
    local dx, dy = nx - x, ny - y
    local d = math.sqrt(dx * dx + dy * dy)
    if d > 0 then
      local v = tank_speed(math.floor(x), math.floor(y))
      if v <= 0 then v = tank_speed(cx, cy) end
      if v <= 0 then break end
      t = t + d * 256 / v
      x, y = nx, ny
      nodes[#nodes + 1] = { x, y, t }
    end
  end
  return nodes, t, #nodes > 1
end

-- A cursor over route nodes: f(t) = the tank's place on tick t (t must not
-- go down between calls).
function proj.cursor(nodes)
  local i, n = 2, #nodes
  return function(t)
    while i <= n and nodes[i][3] < t do i = i + 1 end
    if i > n then return nodes[n][1], nodes[n][2] end
    local a, b = nodes[i - 1], nodes[i]
    if t <= a[3] then return a[1], a[2] end
    local f = (t - a[3]) / (b[3] - a[3])
    return a[1] + (b[1] - a[1]) * f, a[2] + (b[2] - a[2]) * f
  end
end

-- The man's walk to the tank (lgm.c lgmReturn / lgmReturnStepCore, in
-- tiles): from (x, y) on tick t, each tick he turns to the tank's place
-- tank_at(t, x, y) and steps his square's man speed (race walk: a square of
-- man speed 0 is MAN_SPEED_BLESSED), the y step and then the x step, each
-- only onto a square he can walk or the blessed square (bx, by: until he
-- steps off it). With the tank in a boat (inboat) and within
-- rules.lgm_boat_return_offset (LGM_TANKBOAT_RETURN) on both axes, any
-- square. He is home when he is within rules.lgm_return_tolerance
-- (LGM_RETURN_MAX_GOAL) of the tank on both axes (lgmReturn). A static tank
-- gives walk()'s walk back. Appends { mx, my, t } for each square he steps
-- onto to out. Returns the home tick, or nil when he is not home by tick H
-- (stuck). A tick where neither he nor the tank moves repeats for ever:
-- stuck at once.
function proj.intercept(out, x, y, t, tank_at, H, bx, by, inboat, rules)
  local tol = ((rules and rules.lgm_return_tolerance) or 128) / 256
  local boff = ((rules and rules.lgm_boat_return_offset) or 160) / 256
  local cmx, cmy = math.floor(x), math.floor(y)
  local px, py, ptx, pty
  while true do
    local tx, ty = tank_at(t, x, y)
    local dx, dy = tx - x, ty - y
    if math.abs(dx) <= tol and math.abs(dy) <= tol then return t end
    if x == px and y == py and tx == ptx and ty == pty then return nil end
    if t > H then return nil end
    px, py, ptx, pty = x, y, tx, ty
    local d = math.sqrt(dx * dx + dy * dy)
    local boat = inboat and math.abs(dx) < boff and math.abs(dy) < boff
    local step = man_speed(cmx, cmy) / 256
    if step > d then step = d end
    local ux, uy = dx / d * step, dy / d * step
    local ny = y + uy
    local nmy = math.floor(ny)
    if boat or (cmx == bx and nmy == by) or not man_blocked(cmx, nmy) then
      y = ny
    else
      nmy = cmy
    end
    local nx = x + ux
    local nmx = math.floor(nx)
    if boat or (nmx == bx and nmy == by) or not man_blocked(nmx, nmy) then
      x = nx
    end
    t = t + 1
    local qx, qy = math.floor(x), math.floor(y)
    if qx ~= cmx or qy ~= cmy then
      cmx, cmy = qx, qy
      out[#out + 1] = { cmx, cmy, t }
    end
    if bx and (cmx ~= bx or cmy ~= by) then bx, by = nil, nil end
  end
end

-- The trip under the current nav plan, from the man's place (x0, y0)
-- (tiles, floats) on tick 0 (now), in phase "out" (he walks to square
-- (mx, my), then builds `dwell` ticks), "work" (he builds `dwell` more
-- ticks) or "back" (he walks home now). Returns tiles (race.timeline's
-- form), t_out (the tick the build ends; the back phase: 0), t_home (nil:
-- stuck), H (the horizon: the nav end or t_out, the later, plus one walk
-- from where the walk back starts to the nav end).
function proj.trip(info, nodes, t_end, x0, y0, mx, my, dwell, phase)
  local tx, ty = mx + 0.5, my + 0.5
  local out, t_out, bx, by, x, y = {}, 0, nil, nil, x0, y0
  if phase == "out" then
    local t_arr = walk(out, x0, y0, tx, ty, 0)
    local last = out[#out]
    if last[1] == mx and last[2] == my then out[#out] = nil end
    t_out = t_arr + dwell
    out[#out + 1] = { mx, my, t_out }
    x, y, bx, by = tx, ty, mx, my
  elseif phase == "work" then
    t_out = dwell
    out[#out + 1] = { mx, my, t_out }
    x, y, bx, by = tx, ty, mx, my
  else
    out[#out + 1] = { math.floor(x0), math.floor(y0), 0 }
    if math.floor(x0) == mx and math.floor(y0) == my then bx, by = mx, my end
  end
  local en = nodes[#nodes]
  local H = math.max(t_out, t_end) + walk({}, x, y, en[1], en[2], 0)
  local cur = proj.cursor(nodes)
  local th = proj.intercept(out, x, y, t_out, cur, H, bx, by, info.inboat and true or false,
                           info.rules)
  return out, t_out, th, H
end

-- The meet plan from the send: he walks from the tank to square (mx, my)
-- and builds `dwell` ticks (race.timeline's walk out); each tick from the
-- send the tank drives straight at his place at the C.MAP_SPEED of its
-- square and stops before a square it cannot drive; after the build he
-- walks to the tank (proj.intercept). H = the build end plus one walk from
-- the build square back to where the tank stood. Returns tiles, t_out,
-- t_home (nil: stuck), H.
function proj.meet(info, mx, my, dwell)
  local sx, sy = info.tankx / 256, info.tanky / 256
  local tx, ty = mx + 0.5, my + 0.5
  local inboat = info.inboat and true or false
  local out, dense = {}, {}
  local t_arr = walk(out, sx, sy, tx, ty, 0, dense)
  local last = out[#out]
  if last[1] == mx and last[2] == my then out[#out] = nil end
  local t_out = t_arr + dwell
  out[#out + 1] = { mx, my, t_out }
  local ex, ey = sx, sy
  local function drive(px, py)
    local dx, dy = px - ex, py - ey
    local d = math.sqrt(dx * dx + dy * dy)
    if d <= 0 then return end
    local v = tank_speed(math.floor(ex), math.floor(ey)) / 256
    if v <= 0 then return end
    if v > d then v = d end
    local nx, ny = ex + dx / d * v, ey + dy / d * v
    local qx, qy = math.floor(nx), math.floor(ny)
    if (qx ~= math.floor(ex) or qy ~= math.floor(ey)) and tank_blocked(qx, qy, inboat) then
      return
    end
    ex, ey = nx, ny
  end
  -- The walk out and the build: dense[k] is his place on tick k.
  local k = 1
  while k <= t_out do
    local p = dense[k]
    if p then drive(p[1], p[2]) else drive(tx, ty) end
    k = k + 1
  end
  local H = t_out + walk({}, tx, ty, sx, sy, 0)
  local t_last = t_out
  local function tank_at(t, x, y)
    if t > t_last then
      drive(x, y)
      t_last = t
    end
    return ex, ey
  end
  local th = proj.intercept(out, tx, ty, t_out, tank_at, H, mx, my, inboat, info.rules)
  return out, t_out, th, H
end

-- The enemy list the race takes (M.trip's): nil when none is seen.
local function trip_list(state, info)
  local list = M.enemies(state, info)
  if C.BUILDER_TRIP_RACE_MEMORY and C.BUILDER_ENEMY_TANK_KEEPOUT then
    list = race_list(state, info, list)
  end
  return list
end

local function build_dwell(info)
  local rules = info and info.rules
  return (rules and rules.lgm_build_ticks) or C.LGM_BUILD_TIME or 20
end

-- The send test with C.TRIP_RACE_PROJECT_NAV: race the current nav plan;
-- when it is unsafe (the race refuses, or he is stuck), race the meet plan.
-- The meet plan never loosens the static race (the tank waits, as with
-- the knob off): a send the static race refuses stays refused
-- (refit_tripnav_g45ffd: the meet plan passed a far firefight spot the
-- static race refused, and the builder died there). The knob only adds
-- refusals and rescues.
-- Returns the race result of the plan taken (refuse = both unsafe) with
-- r.proj = { plan = "current" | "meet" | "refuse", reason, t_out, stuck,
-- t_home, H, t_end, nav, meet = { danger, nd, nt, t_home, H } }.
local function trip_project(state, info, list, mx, my)
  local world = state and state.world
  local nodes, t_end, nav = proj.route(state, info)
  local dwell = build_dwell(info)
  local tiles, t_out, th, H = proj.trip(info, nodes, t_end, info.tankx / 256, info.tanky / 256,
                                        mx, my, dwell, "out")
  -- Stuck: unsafe whatever the race says; race only the walk out and the
  -- build (the worst enemy and its danger for the log).
  if not th then
    local cut = {}
    for k = 1, #tiles do
      if tiles[k][3] <= t_out then cut[#cut + 1] = tiles[k] end
    end
    tiles = cut
  end
  local res = race.eval(state, world, info, list, mx, my, tiles)
  if not res then return nil end
  local p = { t_out = t_out, stuck = th == nil, t_home = th, H = H, t_end = t_end, nav = nav }
  res.proj = p
  if th and not res.refuse then
    p.plan = "current"
    p.reason = nav and "nav_safe" or "no_nav_safe"
    return res
  end
  local why = th and "nav_unsafe" or "nav_stuck"
  local sres = race.eval(state, world, info, list, mx, my)
  if sres and sres.refuse then
    p.plan = "refuse"
    p.reason = why .. "+static_unsafe"
    sres.proj = p
    return sres
  end
  local mt, m_out, mth, mH = proj.meet(info, mx, my, dwell)
  local mres = race.eval(state, world, info, list, mx, my, mt)
  p.meet = { danger = mres and mres.danger or 0, nd = mres and mres.nd or 0,
             nt = mres and mres.nt or 0, t_home = mth, H = mH }
  if mth and mres and not mres.refuse then
    mres.proj = p
    p.plan = "meet"
    p.reason = why .. "+meet_safe"
    return mres
  end
  p.plan = "refuse"
  p.reason = why .. (mth and "+meet_unsafe" or "+meet_stuck")
  res.refuse = true
  return res
end
race.trip_project = trip_project

-- M.trip's race branch, cached per tick and (target, our square).
local function trip_race(state, info, list, mx, my)
  local now = state and state.tick or 0
  local memo = state and state._btr_memo
  if not (memo and memo.tick == now and memo.info == info) then
    memo = { tick = now, info = info }
    if state then state._btr_memo = memo end
  end
  local key = (my * 256 + mx) * 65536
              + bit.rshift(info.tanky, 8) * 256 + bit.rshift(info.tankx, 8)
  if plain_send(state, mx, my) then key = key + 4294967296 end
  local r = memo[key]
  if r == nil then
    local res
    if C.TRIP_RACE_PROJECT_NAV and C.BUILDER_TRIP_RACE_REACH then
      res = trip_project(state, info, list, mx, my)
    else
      res = race.eval(state, state and state.world, info, list, mx, my)
    end
    r = res and { trip = true, race = true, refuse = res.refuse, danger = res.danger,
                  nd = res.nd, nt = res.nt, e = res.e, push = res.push,
                  shells = res.shells, us = res.us, skip = res.skip,
                  reuse = res.reuse, astar = res.astar, proj = res.proj,
                  lim = res.lim, margin = res.margin, step = res.step } or false
    memo[key] = r
  end
  return r or nil
end

-- The trip test for a send to square (mx, my). nil = knob off, no tank
-- position or no enemy seen; else { trip = true, refuse, L, d_min, n,
-- d_eff, L_max, e, bonus }. bonus (tiles, optional) is added to L_max (the
-- repair bonus; see M.job_bonus). C.BUILDER_TRIP_RACE: { trip = true,
-- race = true, refuse, danger, nd, nt, e, push, shells, us } instead (no
-- bonus); with C.BUILDER_TRIP_RACE_MEMORY a tank last seen in the window
-- counts as seen (e.mem = true, e.seen_t).
function M.trip(state, info, mx, my, bonus)
  if not C.BUILDER_TRIP_LIMIT or not mx or not my then return nil end
  if not (info and info.tankx and info.tanky) then return nil end
  local list = M.enemies(state, info)
  if C.BUILDER_TRIP_RACE then
    -- C.BUILDER_TRIP_RACE_MEMORY: also the tanks last seen in the window.
    if C.BUILDER_TRIP_RACE_MEMORY and C.BUILDER_ENEMY_TANK_KEEPOUT then
      list = race_list(state, info, list)
    end
    if not list then return nil end
    return trip_race(state, info, list, mx, my)
  end
  if not list then return nil end
  local refuse, L, d_min, n, d_eff, L_max, e =
    trip_eval(list, cover_pills(state), info.tankx / 256, info.tanky / 256, mx + 0.5, my + 0.5)
  if not e then return nil end
  if bonus and bonus > 0 then
    L_max = L_max + bonus          -- math.huge stays math.huge
    refuse = L > L_max
  else
    bonus = nil
  end
  return { trip = true, refuse = refuse, L = L, d_min = d_min, n = n,
           d_eff = d_eff, L_max = L_max, e = e, bonus = bonus }
end

-- The trip bonus for a send site: C.BUILDER_TRIP_REPAIR_BONUS_TILES for a
-- pill repair (the pool's topup row, job "pool:topup"), else 0.
function M.job_bonus(job)
  if job == "pool:topup" then return C.BUILDER_TRIP_REPAIR_BONUS_TILES or 0 end
  return 0
end

-- One BUILDER_TRIP_LIMIT line, edge-triggered per site and destination like
-- M.log (key = dest, enemy player, verdict; key_ov replaces it).
function M.trip_log(state, now, job, mx, my, th, extra, key_ov)
  local verdict = th.refuse and "refuse" or "ok"
  local key = key_ov or string.format("%d,%d|%s|%s", mx, my, tostring(th.e.pn), verdict)
  local site = tostring(job)
  local sub = key_ov and "*" or (my * 256 + mx)
  if not edge(state, "_btl_log", site, sub, key, now) then return end
  if th.race then
    print2(string.format(
      "BUILDER_TRIP_RACE t=%d job=%s dest=(%d,%d) danger=%.2f (%d/%d) max=%.2f%s enemy=p%s%s push=%.1f shells=%d%s%s -> %s%s",
      now or 0, site, mx, my, th.danger, th.nd, th.nt, th.lim or C.BUILDER_TRIP_RACE_MAX_DANGER or 0.5,
      (C.TRIP_RACE_LAND_TIME and C.BUILDER_TRIP_RACE_REACH)
        and string.format(" land=M%g", th.margin or C.TRIP_RACE_LAND_MARGIN or 0) or "",
      -- C.DOSSIER_SNIPER: his step, when it is not 5
      tostring(th.e.pn) .. (th.step and string.format(" step=%g", th.step) or ""),
      -- C.BUILDER_TRIP_RACE_MEMORY: the worst enemy is a remembered tank
      -- (not in view): its last-seen tick and square.
      th.e.mem and string.format(" mem_seen_t=%d mem_at=(%d,%d)", th.e.seen_t or 0, th.e.mx, th.e.my) or "",
      th.push or 0, th.shells or 0,
      th.skip and string.format(" skip=%d reuse=%d astar=%d", th.skip, th.reuse, th.astar) or "",
      th.us and string.format(" us=%d", math.floor(th.us + 0.5)) or "",
      verdict, extra and (" " .. extra) or ""))
    return
  end
  print2(string.format(
    "BUILDER_TRIP_LIMIT t=%d job=%s dest=(%d,%d) L=%.1f d_min=%.1f n=%d d_eff=%.1f L_max=%.1f%s enemy=p%s -> %s%s",
    now or 0, site, mx, my, th.L, th.d_min, th.n, th.d_eff, th.L_max,
    th.bonus and string.format(" bonus=%g", th.bonus) or "",
    tostring(th.e.pn), verdict, extra and (" " .. extra) or ""))
end

-- C.TRIP_RACE_PROJECT_NAV: one TRIP_PROJECT_NAV line for a send test,
-- edge-triggered per site and destination like M.trip_log (key = plan,
-- reason, enemy).
function M.proj_log(state, now, job, mx, my, th)
  local p = th and th.proj
  if not p then return end
  local key = string.format("%d,%d|%s|%s|%s", mx, my, p.plan, p.reason, tostring(th.e and th.e.pn))
  if not edge(state, "_tpn_log", tostring(job), my * 256 + mx, key, now) then return end
  local m = p.meet
  print2(string.format(
    "TRIP_PROJECT_NAV t=%d job=%s dest=(%d,%d) plan=%s reason=%s t_out=%.0f stuck=%s nav=%s nav_end=%.0f H=%.0f home=%s danger=%.2f (%d/%d) enemy=p%s%s",
    now or 0, tostring(job), mx, my, p.plan, p.reason, p.t_out, tostring(p.stuck),
    tostring(p.nav), p.t_end or 0, p.H or 0, p.t_home and string.format("%.0f", p.t_home) or "nil",
    th.danger or 0, th.nd or 0, th.nt or 0, tostring(th.e and th.e.pn),
    m and string.format(" meet_danger=%.2f (%d/%d) meet_home=%s meet_H=%.0f", m.danger, m.nd, m.nt,
                        m.t_home and string.format("%.0f", m.t_home) or "nil", m.H or 0) or ""))
end

-- C.TRIP_RACE_PROJECT_NAV: the nav chain's signature. The nav "changes"
-- when its end square or goal changes (steering rebuilds the chain table
-- each replan and trims it as the tank drives, so neither the table nor
-- its length is a change).
local function chain_sig(state)
  local pf = state.pf
  local c = pf and pf.path_chain
  if not c or #c < 2 then return "none" end
  return string.format("%d,%d|%s|%s", c[#c - 1], c[#c], tostring(pf.chain_goal_kind),
                       tostring(pf.chain_goal_tid))
end

-- The trip record (state._trip_out) for a send issued this tick to square
-- (mx, my) (init.lua, where state._lgm_dispatch is set). Only a send that
-- this tick's trip race passed (M.trip's memo) gets one: the meet plan when
-- that race chose it. Fields: tick, mx, my, meet (nil, or the reason),
-- chain (chain_sig at the last check), out_seen, reach_tick, last_d,
-- np (samples in a row with no progress).
function M.trip_start(state, info, mx, my, now)
  if not (C.TRIP_RACE_PROJECT_NAV and state and mx and my and info and info.tankx) then return end
  state._trip_out = nil
  local memo = state._btr_memo
  local r = nil
  if memo and memo.tick == now and memo.info == info then
    r = memo[(my * 256 + mx) * 65536 + bit.rshift(info.tanky, 8) * 256 + bit.rshift(info.tankx, 8)
             + (plain_send(state, mx, my) and 4294967296 or 0)]
  end
  local exempt = false
  if r == nil then
    -- A send with no race this tick (the firefight guard spot's emergency
    -- exemption): it goes anyway; project it now for the record, so the
    -- live checks watch his walk back. Both plans unsafe: meet him (the
    -- send is made; driving off is the worse plan).
    r = M.trip(state, info, mx, my)
    exempt = true
  end
  if not (r and r.proj and (exempt or not r.refuse)) then return end
  local tr = { tick = now, mx = mx, my = my, np = 0, chain = chain_sig(state),
               short = short_send(state, info, mx, my), plain = plain_send(state, mx, my) }
  if r.proj.plan == "meet" then tr.meet = r.proj.reason end
  if exempt and r.proj.plan == "refuse" then tr.meet = r.proj.reason .. "+exempt" end
  state._trip_out = tr
  print2(string.format("TRIP_PROJECT_NAV t=%d send%s dest=(%d,%d) plan=%s reason=%s t_out=%.0f stuck=%s%s",
    now, exempt and " exempt" or "", mx, my, r.proj.plan, r.proj.reason, r.proj.t_out, tostring(r.proj.stuck),
    tr.meet and " -> rescue_lgm (tank drives to meet him)" or ""))
end

local function trip_end(state, now, why)
  local tr = state._trip_out
  state._trip_out = nil
  if tr and BRAIN_DEBUG_MODE then
    print2(string.format("TRIP_PROJECT_NAV t=%d end dest=(%d,%d) why=%s meet=%s", now, tr.mx, tr.my,
                         why, tostring(tr.meet)))
  end
end

-- Each tick (init.lua, before the goal pick): the trip record's life and
-- the live recheck. While he is out on a current-nav trip, on each
-- BUILDER_TRIP_RACE_SAMPLE_TICKS sample from the send and when the nav
-- chain changes, the rest of the trip is raced again from his place
-- (phase out / work / back); the race refuses => the meet plan. On his
-- walk back, at each sample, the builder-to-tank distance not shrinking
-- for TRIP_STUCK_NO_PROGRESS_SAMPLES samples in a row => the meet plan.
-- The projection says he never reaches the tank on its nav (stuck: the
-- tank stops where his walk cannot reach it, e.g. a river square, before
-- the horizon) => the meet plan, as at the send. The stranded checks
-- (lgm_bless) act only once he stands blocked; this acts on the plan.
function M.trip_update(state, info, now)
  local tr = state and state._trip_out
  if not tr then return end
  if not C.TRIP_RACE_PROJECT_NAV then state._trip_out = nil; return end
  local ms = info.man_status
  if ms == C.LGM_DEAD then return trip_end(state, now, "dead") end
  if ms ~= C.LGM_MOVING then
    local ld = state._lgm_dispatch
    if tr.out_seen then return trip_end(state, now, "home") end
    if not ld or ld.tick ~= tr.tick then return trip_end(state, now, "no_dispatch") end
    return
  end
  tr.out_seen = true
  if not (info.man_x and info.man_y and info.tankx and info.tanky) then return end
  local x, y = info.man_x / 256, info.man_y / 256
  local qx, qy = math.floor(x), math.floor(y)
  if not tr.reach_tick and qx == tr.mx and qy == tr.my then tr.reach_tick = now end
  if tr.meet then return end
  local dwell = build_dwell(info)
  local phase, left = "out", dwell
  if tr.reach_tick then
    left = dwell - (now - tr.reach_tick)
    phase = left > 0 and "work" or "back"
  end
  local step = C.BUILDER_TRIP_RACE_SAMPLE_TICKS or 50
  local sample = (now - tr.tick) % step == 0
  local chain = chain_sig(state)
  local nav_new = chain ~= tr.chain
  tr.chain = chain
  if not (sample or nav_new) then return end
  local why
  -- No progress home (samples only).
  if sample and phase == "back" then
    local dx, dy = info.tankx / 256 - x, info.tanky / 256 - y
    local d = math.sqrt(dx * dx + dy * dy)
    if tr.last_d and d >= tr.last_d then tr.np = tr.np + 1 else tr.np = 0 end
    tr.last_d = d
    if tr.np >= (C.TRIP_STUCK_NO_PROGRESS_SAMPLES or 2) then why = "no_progress" end
  end
  local res, t_out, th, H
  local list = trip_list(state, info)
  if list then
    local nodes, t_end = proj.route(state, info)
    local tiles
    tiles, t_out, th, H = proj.trip(info, nodes, t_end, x, y, tr.mx, tr.my, left, phase)
    local emx, emy = tr.mx, tr.my
    if phase == "back" then emx, emy = -1, -1 end
    res = race.eval(state, state.world, info, list, emx, emy, tiles)
    if not why and not th then why = "stuck" end
    if not why and res and res.refuse then why = "unsafe" end
  end
  if why then tr.meet = why end
  print2(string.format(
    "TRIP_PROJECT_NAV t=%d live dest=(%d,%d) phase=%s on=%s plan=%s reason=%s t_out=%.0f stuck=%s home=%s H=%.0f danger=%s np=%d%s",
    now, tr.mx, tr.my, phase, (sample and "sample" or "") .. (nav_new and (sample and "+nav" or "nav") or ""),
    why and "meet" or "current", why or "safe", t_out or 0, tostring(th == nil and t_out ~= nil),
    th and string.format("%.0f", th) or "nil", H or 0,
    res and string.format("%.2f(%d/%d)p%s", res.danger, res.nd, res.nt, tostring(res.e and res.e.pn)) or "none",
    tr.np, why and " -> rescue_lgm (tank drives to meet him)" or ""))
end

-- The urgent replan edge (init.lua): "meet" the first tick the trip is on
-- the meet plan with him out and the goal not yet rescue_lgm; "builder_back"
-- once per meet goal when its trip is over. nil otherwise.
function M.trip_edge(state, info)
  if not C.TRIP_RACE_PROJECT_NAV then return nil end
  local tr = state._trip_out
  local g = state.goal
  if tr and tr.meet and not tr.edge and info.man_status == C.LGM_MOVING
     and not (g and g.kind == "rescue_lgm") then
    tr.edge = true
    return "meet"
  end
  if g and g.kind == "rescue_lgm" and g._trip_meet and not (tr and tr.meet)
     and state._trip_edge_goal ~= g then
    state._trip_edge_goal = g
    return "builder_back"
  end
  return nil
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
  local th = M.trip(state, info, mx, my, M.job_bonus(job))
  if not th then return false end
  if th.proj then M.proj_log(state, now or 0, job, mx, my, th) end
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
  if hit.race then
    row.reject = string.format("trip_race(p%s%s danger=%.2f %d/%d max=%.2f push=%.1f)",
                               tostring(hit.e.pn),
                               hit.e.mem and string.format(" mem@t=%d", hit.e.seen_t or 0) or "",
                               hit.danger, hit.nd, hit.nt,
                               hit.lim or C.BUILDER_TRIP_RACE_MAX_DANGER or 0.5, hit.push or 0)
    row.reject_key = "trip_race:p" .. tostring(hit.e.pn)
    return true
  end
  if hit.trip then
    row.reject = string.format("trip_limit(p%s L=%.1f L_max=%.1f d_min=%.1f n=%d%s)",
                               tostring(hit.e.pn), hit.L, hit.L_max, hit.d_min, hit.n,
                               hit.bonus and string.format(" bonus=%g", hit.bonus) or "")
    row.reject_key = "trip_limit:p" .. tostring(hit.e.pn)
    return true
  end
  row.reject = string.format("enemy_keepout(p%s %s d=%.1f r=%g on=%s)",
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
  -- The tank drives up to the square before it sends him: the short-send
  -- radius. The send itself is tested again from where the tank then stands.
  local e, d = hit_at(ctx.list, cx, cy, true)
  if e then
    ctx.n = ctx.n + 1
    if not ctx.first then ctx.first = { x = cx, y = cy, hit = { e = e, dist = d, on = "target" } } end
    return true
  end
  return false
end

function M.cand_ctx(state, info)
  local list = M.enemies(state, info)
  if not list then return nil end
  return setmetatable({ list = list, n = 0 }, Ctx)
end

-- After the scan: one reject_cand line (edge-triggered) naming the first
-- rejected square and how many were rejected.
function M.log_cands(state, ctx, now)
  if not ctx then return end
  if ctx.n > 0 and ctx.first then
    local f = ctx.first
    M.log(state, now or 0, "place_scan", f.x, f.y, f.hit, "reject_cand",
          string.format("n=%d", ctx.n), "p" .. tostring(f.hit.e.pn))
  end
end

return M
