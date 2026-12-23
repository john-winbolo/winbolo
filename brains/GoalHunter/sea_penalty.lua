-- =========================================================================
-- sea_penalty.lua -- the deep-sea proximity term of strategic pill placement
-- (C.PLACE_DEEP_SEA_PENALTY, Andrew 2026-12-06). goals.lua reaches this
-- module as M.sp (the goals main chunk is at Lua's 200-local cap, and
-- score_cell is at its upvalue cap, so nothing here is a goals.lua local).
--
--   d    straight-line distance (tile centres) from the square to the
--        nearest deep-sea square (C.T_DEEPSEA), searched within
--        PLACE_DEEP_SEA_PENALTY_RADIUS only (dx*dx + dy*dy <= R*R). An
--        off-map square counts as deep sea (the map edge is sea); an
--        unknown square does not. This is the PLACE_SUPPORT_TERMS dead
--        term's test (longbuild.lua LB.place_terms).
--   sea  -MAX x (MIN / MAX)^((d - 1) / (R - 1)), MAX = PLACE_DEEP_SEA_
--        PENALTY_MAX, MIN = PLACE_DEEP_SEA_PENALTY_MIN, R = PLACE_DEEP_SEA_
--        PENALTY_RADIUS. With 250 / 100 / 6 that is -250 x 0.4^((d - 1)/5):
--        d=1 -250, sqrt2 -232.1, 2 -208.2, 3 -173.4, 4 -144.4, 5 -120.2,
--        6 -100. No deep sea within R: 0.
--   Exempt (sea 0): the square is within PLACE_DEEP_SEA_EXEMPT_RADIUS
--        (straight line) of any base the brain knows (any owner) or of any
--        player start square (world.starts, from info.gameinfo.starts).
--
--   Reject (C.PLACE_DEEP_SEA_REJECT, Andrew 2026-12-06): with both knobs
--        on, a square that would get a sea term (SP.rej) is not a
--        candidate at all, so the term itself never adds anything.
--
-- Deep sea does not change and bases and starts do not move, so a square's
-- value is worked out once, on first use, and kept. The cache is keyed by
-- the map (info.gameinfo.mapname), the known base squares (a base can be
-- learned late, or seeded at (0,0) before its square arrives), the start
-- squares and the four constants. A new key drops the cache.
-- Terrain is read with U.ttype_peek (never U.ttype: that is a change
-- detector; see longbuild.lua's header).
-- =========================================================================

local C = require("constants")
local U = require("util")

local SP = {}

local MAPW = C.MAP_W

-- Disc offsets with dx*dx + dy*dy <= r*r, nearest first. Built per radius.
local offsets_by_r = {}
local function offsets(r)
  local o = offsets_by_r[r]
  if o then return o end
  o = {}
  for dy = -r, r do
    for dx = -r, r do
      local d2 = dx * dx + dy * dy
      if d2 <= r * r then o[#o + 1] = { dx, dy, d2 } end
    end
  end
  table.sort(o, function(a, b)
    if a[3] ~= b[3] then return a[3] < b[3] end
    if a[2] ~= b[2] then return a[2] < b[2] end
    return a[1] < b[1]
  end)
  offsets_by_r[r] = o
  return o
end

local cur = nil   -- the live cache (one map at a time)

-- Exempt squares: bases in id order ((0,0) seeds left out), then starts
-- in list order. Each entry { mx, my, "base" | "start" }.
local function exempt_list(world)
  local ids = {}
  for id, b in pairs(world.bases or {}) do
    if b.mx and b.my and not (b.mx == 0 and b.my == 0) then ids[#ids + 1] = id end
  end
  table.sort(ids)
  local list, parts = {}, {}
  for _, id in ipairs(ids) do
    local b = world.bases[id]
    list[#list + 1] = { b.mx, b.my, "base" }
    parts[#parts + 1] = "b" .. (b.my * MAPW + b.mx)
  end
  for _, st in ipairs(world.starts or {}) do
    list[#list + 1] = { st.mx, st.my, "start" }
    parts[#parts + 1] = "s" .. (st.my * MAPW + st.mx)
  end
  return list, table.concat(parts, ",")
end

-- The cache for this map. peek(mx, my) = terrain type (default
-- U.ttype_peek; the tests pass their own).
function SP.ctx(world, info, peek)
  local gi = info and info.gameinfo
  local r = C.PLACE_DEEP_SEA_PENALTY_RADIUS or 6
  local ex = C.PLACE_DEEP_SEA_EXEMPT_RADIUS or 5
  local mx = C.PLACE_DEEP_SEA_PENALTY_MAX or 250
  local mn = C.PLACE_DEEP_SEA_PENALTY_MIN or 100
  local exl, sig = exempt_list(world)
  local key = string.format("%s|%d|%d|%g|%g|%s", tostring(gi and gi.mapname or "?"), r, ex, mx, mn, sig)
  if cur and cur.key == key and cur.peek == (peek or U.ttype_peek) then return cur end
  cur = { key = key, peek = peek or U.ttype_peek, r = r, ex2 = ex * ex,
          max = mx, ratio = (mx ~= 0) and (mn / mx) or 0,
          span = (r > 1) and (r - 1) or 1,
          off = offsets(r), exempt = exl,
          pen = {}, dist = {} }
  return cur
end

-- Log text for a scan row (p_sea / p_sea_d / p_sea_ex from score_cell):
-- "-" = term not applied, "0(base)" / "0(start)" = exempt, "0(none)" = no
-- deep sea within R, else "<sea>(d=<d>)".
function SP.fmt(c)
  if not c.p_sea then return "-" end
  if c.p_sea_ex then return "0(" .. tostring(c.p_sea_ex) .. ")" end
  if not c.p_sea_d then return "0(none)" end
  return string.format("%.1f(d=%.2f)", c.p_sea, c.p_sea_d)
end

-- Drop the cache (tests).
function SP.reset() cur = nil end

-- sea (<= 0), d (nil = no deep sea within R), exempt ("base" / "start" =
-- within EXEMPT_RADIUS of one, else false).
function SP.at(g, cx, cy)
  local k = cy * MAPW + cx
  local p = g.pen[k]
  if p ~= nil then
    local d = g.dist[k]
    if type(d) == "string" then return 0, nil, d end
    return p, d or nil, false
  end
  for _, e in ipairs(g.exempt) do
    local dx, dy = e[1] - cx, e[2] - cy
    if dx * dx + dy * dy <= g.ex2 then
      g.pen[k], g.dist[k] = 0, e[3]
      return 0, nil, e[3]
    end
  end
  local peek, DS = g.peek, C.T_DEEPSEA
  local off = g.off
  for i = 1, #off do
    local o = off[i]
    local x, y = cx + o[1], cy + o[2]
    if x < 0 or y < 0 or x >= MAPW or y >= MAPW or peek(x, y) == DS then
      local d = math.sqrt(o[3])
      p = 0 - g.max * g.ratio ^ ((d - 1) / g.span)
      g.pen[k], g.dist[k] = p, d
      return p, d, false
    end
  end
  g.pen[k], g.dist[k] = 0, false
  return 0, nil, false
end

-- C.PLACE_DEEP_SEA_REJECT (Andrew, 2026-12-06): true = the square would get
-- a sea term (deep sea within R, not exempt), so the scan drops it. cnt
-- (optional, per scan) = { n = 0 }: counts the rejects and keeps the first
-- one (x, y, d) for the log. The caller tests the knob and the deep /
-- pair2 exemptions (the same squares as term 17b).
function SP.rej(g, cx, cy, cnt)
  local _, d, ex = SP.at(g, cx, cy)
  if d == nil or ex then return false end
  if cnt then
    cnt.n = cnt.n + 1
    if not cnt.x then cnt.x, cnt.y, cnt.d = cx, cy, d end
  end
  return true
end

-- After the scan: one PLACE_DEEP_SEA_REJECT line naming the first rejected
-- square, how many were rejected and the pick. Edge-triggered on that text
-- (the pool runs this scan often). site: nil = "strategic_scan" (the scan,
-- state._place_dsr_log), "front_fallback" (place_fallback.lua's pick,
-- state._pff_dsr_log).
function SP.log_rej(state, cnt, now, bx, by, site)
  if not cnt or cnt.n == 0 then return end
  local key = string.format("%d,%d,%d,%s,%s", cnt.n, cnt.x, cnt.y, tostring(bx), tostring(by))
  local f = site and "_pff_dsr_log" or "_place_dsr_log"
  if state[f] == key then return end
  state[f] = key
  require("print2")(string.format(
    "PLACE_DEEP_SEA_REJECT t=%d site=%s rejected=%d first=(%d,%d) d=%.2f radius=%d -> best=%s",
    now or 0, site or "strategic_scan", cnt.n, cnt.x, cnt.y, cnt.d, C.PLACE_DEEP_SEA_PENALTY_RADIUS or 6,
    bx and string.format("(%d,%d)", bx, by) or "none"))
end

return SP
