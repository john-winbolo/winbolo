-- =========================================================================
-- place_line.lua -- C.PLACE_SCAN_PILL_LINE (Andrew, 2026-12-05): a second
-- placement scan square around the pill line, when the line is out of reach
-- of the tank square.
--
-- goals.lua eval_place_pill_strategic scans a square of R tiles around the
-- TANK. A tank deep in its own ground never sees the front band, so a front
-- need ends in PLACE_NO_SPOT (debug session 20261205_025622_1_helm_vs_mast_bcb
-- bot1 t=16647: tank (105,117), front band east of x=117).
--
-- Pill line ("band") tile: our influence > 0, on the front line (an
-- orthogonal neighbour in enemy influence < 0: PP.on_front_line), and a front
-- target (PP.front_targets: hostile / neutral pill not in a tank, hostile
-- base) within PLACE_FRONT_TARGET_RANGE tiles (Euclidean, inclusive).
--
-- Line centre: the band tile nearest the pill war zone midpoint
-- (detect_pill_war_zone), else nearest the tank. Ties: the lower y*256+x.
-- The search looks only in the boxes around the front targets, nearest
-- target first, and stops when no tile of a further box can be nearer.
--
-- goals.lua reaches this module with require() at run time (the goals main
-- chunk is at Lua's 200-local cap). Knob off: never required.
--
--   M.prep(...)    nil = no second scan (a PLACE_LINE_SCAN_SKIP line on
--                  change), else the clamped square { x0, x1, y0, y1, cx,
--                  cy, d } to score.
--   M.report(...)  the PLACE_LINE_SCAN line, on change.
-- =========================================================================

local C      = require("constants")
local U      = require("util")
local cpf    = require("cpathfinder")
local PP     = require("pill_portfolio")
local print2 = require("print2")

local M = {}

-- The front target list: PP.front_targets when PLACE_FRONT_NEED_TARGET is on
-- (the scan's own list), else the same rule built here.
local function targets(world, tgts)
  if tgts then return tgts end
  local t = {}
  for id, p in pairs(world.pills or {}) do
    if (p.owner == "hostile" or p.owner == "neutral")
       and not p.in_tank and p.mx and p.my then
      t[#t + 1] = { p.mx, p.my, "pill", id }
    end
  end
  for id, b in pairs(world.bases or {}) do
    if b.owner == "hostile" and b.mx and b.my then
      t[#t + 1] = { b.mx, b.my, "base", id }
    end
  end
  return t
end

-- The band tile nearest (px, py), or nil. fire: nil, or a list of { x, y }
-- pill tiles; a tile within PILL_FIRE_RANGE (Euclidean, tile centres,
-- inclusive) of one of them is not a candidate (C.PLACE_LINE_CENTRE_OUT_OF_FIRE).
function M.centre(world, tgts, px, py, fire)
  tgts = targets(world, tgts)
  local fr = C.PILL_FIRE_RANGE or 8
  local fr2 = fr * fr
  local nf = fire and #fire or 0
  local n = #tgts
  if n == 0 then return nil end
  local r  = C.PLACE_FRONT_TARGET_RANGE or C.PILL_FIRE_RANGE or 8
  local r2 = r * r
  local ri = math.floor(r)
  -- Targets by the lower bound of the distance from (px, py) to a tile in
  -- range of them.
  local order = {}
  for i = 1, n do
    local e = tgts[i]
    local dx, dy = e[1] - px, e[2] - py
    local lb = math.sqrt(dx * dx + dy * dy) - r
    if lb < 0 then lb = 0 end
    order[i] = { lb, e[1], e[2] }
  end
  table.sort(order, function(a, b)
    if a[1] ~= b[1] then return a[1] < b[1] end
    if a[3] ~= b[3] then return a[3] < b[3] end
    return a[2] < b[2]
  end)
  local best_d2, bx, by, bk = math.huge, nil, nil, nil
  local seen = {}
  for i = 1, n do
    local o = order[i]
    if o[1] * o[1] > best_d2 then break end
    local tx, ty = o[2], o[3]
    local y0, y1 = math.max(1, ty - ri), math.min(254, ty + ri)
    local x0, x1 = math.max(1, tx - ri), math.min(254, tx + ri)
    for y = y0, y1 do
      local ddy = y - ty
      local qy = y - py
      for x = x0, x1 do
        local ddx = x - tx
        if ddx * ddx + ddy * ddy <= r2 then
          local qx = x - px
          local d2 = qx * qx + qy * qy
          local k = y * 256 + x
          if (d2 < best_d2 or (d2 == best_d2 and k < bk)) and not seen[k] then
            seen[k] = true
            local hot = false
            for j = 1, nf do
              local f = fire[j]
              local fx, fy = x - f[1], y - f[2]
              if fx * fx + fy * fy <= fr2 then hot = true; break end
            end
            if not hot and (cpf.influence_at(x, y) or 0) > 0
               and PP.on_front_line(x, y) then
              best_d2, bx, by, bk = d2, x, y, k
            end
          end
        end
      end
    end
  end
  return bx, by
end

-- Team pill counts, the builder.spare_pill_panic way. util = pills in a tank
-- (ours or an ally's), total = those + live friendly pills on the map; each
-- at least our own carry.
function M.team_counts(world, carry)
  local util, total = 0, 0
  for _, p in pairs(world.pills or {}) do
    if p.in_tank then
      if p.owner == "friendly" or p.owner == "allied" then
        util = util + 1
        total = total + 1
      end
    elseif p.owner == "friendly" and (p.health or 0) > 0 then
      total = total + 1
    end
  end
  if util < carry then util = carry end
  if total < carry then total = carry end
  return util, total
end

local function skip(state, why, detail)
  state._pls_box = nil
  local key = why .. (detail or "")
  if state._pls_log ~= key then
    state._pls_log = key
    print2(string.format("PLACE_LINE_SCAN_SKIP t=%d why=%s%s",
      state.tick or 0, why, detail or ""))
  end
  return nil
end

-- tmx, tmy: the tank square centre; R: the scan radius (after the capacity
-- clamp); wz_mx, wz_my: the war zone midpoint or nil; tgts: the scan's front
-- target list (nil when PLACE_FRONT_NEED_TARGET is off).
function M.prep(state, world, info, tmx, tmy, R, wz_mx, wz_my, tgts)
  local carry = info.carried_pills or 0
  -- Team utility rule: the last needed blocker stays close.
  local tu, total = M.team_counts(world, carry)
  -- C.UTIL_RESERVE_TEAM_VIEW: allies' pills about to go down count as
  -- placed, as the PLACE_HOLD_UTIL guard counts them. Knob off: as is.
  tu, total = require("place_pending").team_util(state, world, info, tu, total, state.tick)
  local ut = PP.targets(total).utility
  if tu <= ut and carry == 1 then
    return skip(state, "team_util", string.format(" team_util=%d target=%d carry=%d", tu, ut, carry))
  end
  local px, py = tmx, tmy
  if wz_mx then px, py = wz_mx, wz_my end
  local cx, cy = M.centre(world, tgts, px, py)
  if not cx then return skip(state, "no_band") end
  local d = math.max(math.abs(cx - tmx), math.abs(cy - tmy))
  if d <= R then
    return skip(state, "near_tank", string.format(" centre=(%d,%d) tank_dist=%d R=%d", cx, cy, d, R))
  end
  local box = { x0 = U.mclamp(cx - R), x1 = U.mclamp(cx + R),
                y0 = U.mclamp(cy - R), y1 = U.mclamp(cy + R),
                cx = cx, cy = cy, d = d, r = R, tick = state.tick or 0,
                px = px, py = py }
  state._pls_box = box
  return box
end

-- Live hostile / neutral pills on the map (not in a tank): the pills whose
-- fire C.PLACE_LINE_CENTRE_OUT_OF_FIRE keeps the extra centre out of.
local function fire_pills(world)
  local t = {}
  for _, p in pairs(world.pills or {}) do
    if (p.owner == "hostile" or p.owner == "neutral") and not p.in_tank
       and (p.health or 0) > 0 and p.mx and p.my then
      t[#t + 1] = { p.mx, p.my }
    end
  end
  return t
end

-- Tiles of square a that are also in square b.
local function overlap(a, b)
  local w = math.min(a.x1, b.x1) - math.max(a.x0, b.x0) + 1
  local h = math.min(a.y1, b.y1) - math.max(a.y0, b.y0) + 1
  if w <= 0 or h <= 0 then return 0 end
  return w * h
end

-- C.PLACE_LINE_CENTRE_OUT_OF_FIRE (bug fix 2026-12-05, 20261205_131558 bcb
-- bot1 t=19847): the line centre (130,127) sat next to neutral pill #3
-- (131,130), so every line square spot was in its fire. One more square of
-- the same R around the band tile nearest the same point (war zone midpoint,
-- else the tank) that is out of fire of every live hostile / neutral pill.
-- The old line square stays; both feed the same candidate list. nil when no
-- band tile is out of fire, the tile is the old centre, or more than half of
-- the new square is in the old line square or the tank square (tsq).
-- box.extra = the square (the heatmap shows it); log PLACE_LINE_EXTRA.
function M.prep_extra(state, world, box, tsq, tgts)
  box.extra = nil
  local fire = fire_pills(world)
  if #fire == 0 then return nil end
  local cx, cy = M.centre(world, tgts, box.px, box.py, fire)
  local why = nil
  local ex = nil
  if not cx then
    why = "none_out_of_fire"
  elseif cx == box.cx and cy == box.cy then
    why = "same_centre"
  else
    local R = box.r
    ex = { x0 = U.mclamp(cx - R), x1 = U.mclamp(cx + R),
           y0 = U.mclamp(cy - R), y1 = U.mclamp(cy + R), cx = cx, cy = cy }
    local area = (ex.x1 - ex.x0 + 1) * (ex.y1 - ex.y0 + 1)
    local ol = math.max(overlap(ex, box), overlap(ex, tsq))
    if ol * 2 > area then
      why = string.format("overlap centre=(%d,%d) tiles=%d/%d", cx, cy, ol, area)
      ex = nil
    end
  end
  local key = why and ("x" .. why)
              or string.format("x%d:%d|%d:%d", box.cx, box.cy, cx, cy)
  if state._plx_log ~= key then
    state._plx_log = key
    if why then
      print2(string.format("PLACE_LINE_EXTRA_SKIP t=%d line=(%d,%d) why=%s",
        state.tick or 0, box.cx, box.cy, why))
    else
      print2(string.format("PLACE_LINE_EXTRA t=%d line=(%d,%d) centre=(%d,%d) R=%d",
        state.tick or 0, box.cx, box.cy, cx, cy, box.r))
    end
  end
  box.extra = ex
  return ex
end

-- The second scan's own best row: the best of all_cands[n0 + 1 ..].
function M.report(state, box, all_cands, n0, best_row)
  local lb = nil
  for i = n0 + 1, #all_cands do
    local c = all_cands[i]
    if not lb or c.score > lb.score then lb = c end
  end
  local key = string.format("%d:%d:%d|%s", box.cx, box.cy, box.r,
    lb and string.format("%d:%d", lb.mx, lb.my) or "none")
  if state._pls_log ~= key then
    state._pls_log = key
    print2(string.format("PLACE_LINE_SCAN t=%d centre=(%d,%d) tank_dist=%d R=%d best=%s score=%s beats_tank_square=%s",
      state.tick or 0, box.cx, box.cy, box.d, box.r,
      lb and string.format("(%d,%d)", lb.mx, lb.my) or "none",
      lb and string.format("%.0f", lb.score) or "n/a",
      (lb and lb == best_row) and "yes" or "no"))
  end
  return lb
end

-- C.PLACE_LINE_CENTRE_OUT_OF_FIRE: the extra square's own best row (the best
-- of all_cands[n0 + 1 ..]), logged on change as PLACE_LINE_EXTRA_BEST.
function M.report_extra(state, ex, all_cands, n0, best_row)
  local lb = nil
  for i = n0 + 1, #all_cands do
    local c = all_cands[i]
    if not lb or c.score > lb.score then lb = c end
  end
  local key = string.format("%d:%d|%s", ex.cx, ex.cy,
    lb and string.format("%d:%d", lb.mx, lb.my) or "none")
  if state._plxb_log ~= key then
    state._plxb_log = key
    print2(string.format("PLACE_LINE_EXTRA_BEST t=%d centre=(%d,%d) best=%s score=%s wins=%s",
      state.tick or 0, ex.cx, ex.cy,
      lb and string.format("(%d,%d)", lb.mx, lb.my) or "none",
      lb and string.format("%.0f", lb.score) or "n/a",
      (lb and lb == best_row) and "yes" or "no"))
  end
  return lb
end

return M
