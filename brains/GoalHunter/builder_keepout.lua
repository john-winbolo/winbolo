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
-- Distance is CHEBYSHEV in squares (the larger axis), as util.human_ally_near
-- and the other "within N tiles" rules. The radius is per enemy:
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
-- tank drives up before the builder leaves).
--
-- No recall: a player brain cannot call the builder back (lgmRecall is a
-- scenario op only; quick_repair.lua outbound_check says the same), so a
-- builder already out is not touched.
--
-- Log (edge-triggered per site: once while the same deny holds):
--   BUILDER_KEEPOUT t= job= target=(x,y) enemy=pN@(x,y) dist= r= bot|human
--     action=deny|reject_cand on=target|path [n=]
-- Knob off: every entry point returns nil / false and nothing is logged.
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
        list[#list + 1] = { mx = e.mx, my = e.my, pn = e.id, r = r, kind = kind }
      end
    end
  else
    local OT, OH = _G.OBJECT_TANK, _G.OBJECT_HOSTILE or 0
    for _, ob in ipairs(info and info.objects or {}) do
      if ob.type == OT and ob.x and ob.y and bit.band(ob.info or 0, OH) ~= 0 then
        local r, kind = M.radius(info, ob.idnum)
        list[#list + 1] = { mx = bit.rshift(ob.x, 8), my = bit.rshift(ob.y, 8),
                            pn = ob.idnum, r = r, kind = kind }
      end
    end
  end
  if #list == 0 then list = nil end
  if state then state._bko_memo = { tick = now, info = info, list = list } end
  return list
end

local function cheb(ax, ay, bx, by)
  local dx, dy = ax - bx, ay - by
  if dx < 0 then dx = -dx end
  if dy < 0 then dy = -dy end
  return (dx > dy) and dx or dy
end

-- The nearest enemy (by Chebyshev distance) inside its radius of (x, y), or
-- nil. Returns the enemy entry and the distance.
local function hit_at(list, x, y)
  local best, bd
  for i = 1, #list do
    local e = list[i]
    local d = cheb(x, y, e.mx, e.my)
    if d <= e.r and (not bd or d < bd) then best, bd = e, d end
  end
  return best, bd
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

-- One BUILDER_KEEPOUT line, edge-triggered per site: printed when the key
-- changes or the same deny comes back after a gap of more than one tick.
-- Key = (target, enemy player, action); the enemy's square is not in it, so
-- a tank moving about keeps one line. key_ov replaces it (the scan's
-- reject_cand line keys on the enemy player only).
function M.log(state, now, job, mx, my, hit, action, extra, key_ov)
  local e = hit.e
  local key = key_ov or string.format("%d,%d|%s|%s", mx, my, tostring(e.pn), action)
  local site = tostring(job)
  local lg = state and state._bko_log
  if state and not lg then lg = {}; state._bko_log = lg end
  local last = lg and lg[site]
  if last and last.key == key and now - last.tick <= 1 then
    last.tick = now
    return
  end
  if lg then lg[site] = { key = key, tick = now } end
  print2(string.format(
    "BUILDER_KEEPOUT t=%d job=%s target=(%d,%d) enemy=p%s@(%d,%d) dist=%d r=%d %s action=%s on=%s%s",
    now or 0, site, mx, my, tostring(e.pn), e.mx, e.my, hit.dist, e.r, e.kind,
    action, hit.on, extra and (" " .. extra) or ""))
end

-- A send site's test: true = do not send (logged action=deny). The walk
-- starts on the tank's square.
function M.deny(state, info, now, job, mx, my)
  if not C.BUILDER_ENEMY_TANK_KEEPOUT then return false end
  local fx = info and info.tankx and bit.rshift(info.tankx, 8)
  local fy = info and info.tanky and bit.rshift(info.tanky, 8)
  local hit = M.check(state, info, mx, my, fx, fy)
  if not hit then return false end
  M.log(state, now or 0, job, mx, my, hit, "deny")
  return true, hit
end

-- Builder pool winner gate: a row the keep-out refuses gets row.reject
-- (the panel / BP_DENY reason) and true; the next row is asked.
function M.pool_deny(state, info, now, row)
  local no, hit = M.deny(state, info, now, "pool:" .. tostring(row.type), row.mx, row.my)
  if not no then return false end
  row.reject = string.format("enemy_keepout(p%s %s d=%d r=%d on=%s)",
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
  if not e then return false end
  ctx.n = ctx.n + 1
  if not ctx.first then ctx.first = { x = cx, y = cy, hit = { e = e, dist = d, on = "target" } } end
  return true
end

function M.cand_ctx(state, info)
  local list = M.enemies(state, info)
  if not list then return nil end
  return setmetatable({ list = list, n = 0 }, Ctx)
end

-- After the scan: one reject_cand line (edge-triggered) naming the first
-- rejected square and how many were rejected.
function M.log_cands(state, ctx, now)
  if not ctx or ctx.n == 0 or not ctx.first then return end
  local f = ctx.first
  M.log(state, now or 0, "place_scan", f.x, f.y, f.hit, "reject_cand",
        string.format("n=%d", ctx.n), "p" .. tostring(f.hit.e.pn))
end

return M
