-- =========================================================================
-- base_shield_v2.lua -- the shielded refuel, second version (2026-12-06).
-- Andrew: "you're allowed to modify behaviour to get better results", with
-- one hard rule: never lose the builder. Design: Fable consultant, from the
-- engine (each number below names its source in constants.lua).
--
--   C.BASE_SHIELD_V2_PLAN  (G1) park point first, then one wall anywhere on
--       its shell ray (M.plan). Used for every pill distance.
--   C.BASE_SHIELD_V2_SCHED (G2) the builder schedule: hits per wall square,
--       the measured pill interval, repair after hit 3 in a shell gap, the
--       depth wall, the first build after a landing on the tank, the tree
--       reserve and the harvest in the repair gaps (M.track, M.gate, M.farm_ok).
--   C.BASE_SHIELD_V2_STAY  (G3) stay or leave the pad (M.verdict), and no
--       fire at the shield pill while the loop runs (M.hold_fire).
--
-- Units: game ticks (gt, 20 ms). The brain thinks once per game tick, so a
-- brain tick (state.tick, now) is one gt (constants.lua
-- BUILDER_POOL_ALLY_CAPTURE_TTL note; src/bolo/internal/tank.h:122-126;
-- init.lua state.tick + 1 per think). Factor 1.
--
-- Its own module so builder.lua, goals.lua and Brain.think gain no new
-- local or upvalue: callers use require("base_shield_v2").
-- =========================================================================

local bit    = require("bitcompat")
local C      = require("constants")
local U      = require("util")
local print2 = require("print2")
local cpf    = require("cpathfinder")

local M = {}

local floor, sqrt, abs = math.floor, math.sqrt, math.abs

-- ── Grid (the same 5x5 park grid as builder.lua base_shield_close_plan) ──
local function grid_es()
  local e = C.REFUEL_PARK_EDGE_MARGIN or 0.15
  return e, (1 - 2 * e) / 4
end
function M.grid_point(bmx, bmy, i, j)
  local e, step = grid_es()
  local tx, ty = bmx + e + step * i, bmy + e + step * j
  return tx, ty, floor(tx * 256 + 0.5), floor(ty * 256 + 0.5)
end

-- Item 9 (tests agent): plan only with the engine-exact shell walk.
function M.exact_sim()
  return rawget(_G, "cpf_simulate_shot_with_tanks") ~= nil and C.SHOT_SIM_ENGINE_EXACT ~= false
end

function M.range_wu()
  return C.PILLBOX_RANGE_WU or 2048
end

-- In range: centre to centre distance <= range, inclusive (util.c:316
-- utilIsItemInRange; pillbox.c:792). Pill centre = square * 256 + 128.
function M.in_range(pmx, pmy, wx, wy, range)
  local dx, dy = wx - (pmx * 256 + 128), wy - (pmy * 256 + 128)
  local r = range or M.range_wu()
  return dx * dx + dy * dy <= r * r
end

-- ── Keyed cache of shell rays (item 8: no single-key thrash) ──
-- rays[k] (k = j*5+i+1): { out = true } (out of range), { miss = true }
-- (the shell misses), or { sq = { key, ... } } the squares the shell enters
-- before it hits the tank, in flight order, pill square and pad left out.
function M.rays(state, pmx, pmy, bmx, bmy)
  local key = ((pmy * 256 + pmx) * 256 + bmy) * 256 + bmx
  local cache = state._bsv2_rays
  if not cache then cache = { n = 0, map = {} }; state._bsv2_rays = cache end
  local r = cache.map[key]
  if r then return r end
  if cache.n >= (C.BSV2_RAY_CACHE_KEYS or 8) then cache.map, cache.n = {}, 0 end
  r = {}
  local ox, oy = pmx * 256 + 128, pmy * 256 + 128
  local range = M.range_wu()
  local tank = { { wx = 0, wy = 0, player_num = 0 } }
  for j = 0, 4 do
    for i = 0, 4 do
      local _, _, wx, wy = M.grid_point(bmx, bmy, i, j)
      local k = j * 5 + i + 1
      if not M.in_range(pmx, pmy, wx, wy, range) then
        r[k] = { out = true }
      else
        tank[1].wx, tank[1].wy = wx, wy
        local tiles = cpf.simulate_shot_with_tanks(ox, oy, wx, wy, cpf.SHOT_PILL, 0, tank, 255)
        local sq, seen, hit = {}, {}, false
        for t = 1, #tiles do
          local tl = tiles[t]
          if tl.hit_type == cpf.SHOT_HIT_TANK then hit = true; break end
          local sk = tl.my * 256 + tl.mx
          if not (tl.mx == pmx and tl.my == pmy) and not (tl.mx == bmx and tl.my == bmy)
             and not seen[sk] then
            seen[sk] = true
            sq[#sq + 1] = sk
          end
        end
        r[k] = hit and { sq = sq } or { miss = true }
      end
    end
  end
  cache.map[key] = r
  cache.n = cache.n + 1
  return r
end

-- ── Square classes ──
local function mined(mx, my)
  local f = rawget(_G, "TERRAIN_MINE_FLAG")
  if not f then return false end
  return bit.band(U.traw(mx, my), f) ~= 0
end
M.mined = mined
-- "stand": a wall or half wall stands (reuse). "forest": weak cover, the
-- builder harvests it then builds. "can": a wall can go up. nil: no wall.
-- Item 6: a boat square takes no wall.
-- C.BSV2_WATER_WALL: "river": a road first, then the wall; swamp is "can".
-- Off: river and swamp take no wall (nil).
function M.square_class(world, mx, my)
  if not U.in_map(mx, my) then return nil end
  local tt = U.ttype(mx, my)
  if tt == C.T_BUILDING or tt == C.T_HALFBUILD then return "stand" end
  local water = C.BSV2_WATER_WALL
  if (tt == C.T_RIVER and not water) or (tt == C.T_SWAMP and not water)
     or tt == C.T_DEEPSEA or tt == C.T_BOAT or tt == C.T_PILLBOX then return nil end
  if world.base_at and world.base_at[U.mkey(mx, my)] then return nil end
  if require("pill_cover").pill_on_square(world, mx, my) then return nil end
  if mined(mx, my) then return nil end
  if tt == C.T_FOREST then return "forest" end
  if tt == C.T_RIVER then return "river" end
  return "can"
end

-- ── Builder walk time (gt) ──
-- Speed per square (bolo_map.h:93-101 MAP_MANSPEED_*, lgm.c:947): road,
-- grass, base, boat 16 wu/gt; forest 8; swamp, crater, rubble 4. On the
-- build square a zero speed (wall, half wall) walks at 16 (lgm.c:948-949,
-- the bless square). Straight line in 1/16-square steps from (fx,fy)
-- (tiles) to the centre of (mx,my).
-- live_physics moves the three BSV2_MAN_SPEED_* values with the man_speed_*
-- rules, so a changed value rebuilds the table.
local SPD, SPD_KEY = nil, nil
function M.man_speed(tt, dest)
  local key = (C.BSV2_MAN_SPEED_ROAD or 0) * 65536 + (C.BSV2_MAN_SPEED_FOREST or 0) * 256
              + (C.BSV2_MAN_SPEED_SLOW or 0)
  if not SPD or SPD_KEY ~= key then
    SPD_KEY = key
    SPD = {
      [C.T_ROAD] = C.BSV2_MAN_SPEED_ROAD, [C.T_GRASS] = C.BSV2_MAN_SPEED_ROAD,
      [C.T_REFBASE] = C.BSV2_MAN_SPEED_ROAD, [C.T_BOAT] = C.BSV2_MAN_SPEED_ROAD,
      [C.T_FOREST] = C.BSV2_MAN_SPEED_FOREST,
      [C.T_SWAMP] = C.BSV2_MAN_SPEED_SLOW, [C.T_CRATER] = C.BSV2_MAN_SPEED_SLOW,
      [C.T_RUBBLE] = C.BSV2_MAN_SPEED_SLOW,
    }
  end
  local s = SPD[tt]
  if s then return s end
  if dest then return C.BSV2_MAN_SPEED_ROAD end
  return C.BSV2_MAN_SPEED_ROAD   -- an off-line square: the walk goes round it
end
-- The engine walk sim (cpf_lgm_travel_ticks_map, the same speed table,
-- destination blessed) when it runs; else the straight line below.
function M.walk_gt(fx, fy, mx, my)
  local sim = rawget(_G, "cpf_lgm_travel_ticks_map")
  if sim then
    local t = sim(floor(fx), floor(fy), mx, my, mx, my, 2000, 150)
    if t and t >= 0 then return t end
  end
  return M.walk_line_gt(fx, fy, mx, my)
end
-- C.BSV2_WATER_WALL: the man cannot walk on river (MAP_MANSPEED 0), only
-- onto his target square, so a river square the walk sim cannot reach from
-- the pad (a river corner between two water side squares) takes no road.
-- No walk sim (unit tests): true.
function M.river_reach_ok(bmx, bmy, rx, ry)
  local sim = rawget(_G, "cpf_lgm_travel_ticks_map")
  if not sim then return true end
  local t = sim(bmx, bmy, rx, ry, rx, ry, 2000, 150)
  return t ~= nil and t >= 0
end
function M.walk_line_gt(fx, fy, mx, my)
  local tx, ty = mx + 0.5, my + 0.5
  local dx, dy = tx - fx, ty - fy
  local len = sqrt(dx * dx + dy * dy)
  if len < 1e-6 then return 0 end
  local n = math.max(1, math.ceil(len * 16))
  local seg = len * 256 / n
  local t = 0
  for s = 1, n do
    local f = (s - 0.5) / n
    local sx, sy = floor(fx + dx * f), floor(fy + dy * f)
    local dest = sx == mx and sy == my
    local tt = U.in_map(sx, sy) and U.ttype(sx, sy) or C.T_GRASS
    t = t + seg / M.man_speed(tt, dest)
  end
  return math.ceil(t)
end
-- Ticks until a builder walking from the tank to (mx,my) is off the pad
-- square and BSV2_BURST_CLEAR_WU from the tank (a shell on the tank kills
-- him on the pad square, else within that distance). nil: never on this walk.
function M.clear_gt(tx, ty, bmx, bmy, mx, my)
  local cx, cy = mx + 0.5, my + 0.5
  local dx, dy = cx - tx, cy - ty
  local len = sqrt(dx * dx + dy * dy)
  if len < 1e-6 then return nil end
  local n = math.max(1, math.ceil(len * 16))
  local seg = len * 256 / n
  local t = 0
  local need = (C.BSV2_BURST_CLEAR_WU or 144) / 256
  for s = 1, n do
    local f = s / n
    local px, py = tx + dx * f, ty + dy * f
    local sx, sy = floor(px), floor(py)
    local tt = U.in_map(sx, sy) and U.ttype(sx, sy) or C.T_GRASS
    t = t + seg / M.man_speed(tt, sx == mx and sy == my)
    local ox, oy = px - tx, py - ty
    if not (sx == bmx and sy == bmy) and ox * ox + oy * oy >= need * need then
      return math.ceil(t)
    end
  end
  return nil
end

-- ── G1: the plan ──
-- Returns walls (new walls to build, {mx,my}; 0 or 1) and the park record
-- pk (builder.lua's shape, plus v2 fields), or nil (no plan: the caller
-- falls back to the old rules).
-- Andrew (2026-12-06): "we'll always need just one square beside the tank
-- (or in the 8 surrounding tiles)". A parked tank is shot along one ray,
-- and that ray enters the pad through a pad neighbour square (unless the
-- pill is that square). So the shield is ONE wall, on one of the 8 pad
-- neighbours; no far wall, no second wall, no depth wall.
--   A. A grid point out of range (centre distance > range) or missed by
--      the shell needs no wall.
--   B. Park point first, then the one neighbour wall on its ray. The park
--      point and its 8 grid neighbours (the tank wobble margin) must all
--      be covered. A neighbour off the grid counts as open, so an edge
--      point never has full margin: knockback there leaves the pad. No such
--      point: the point with the most covered neighbours (pk.margin < 8),
--      the park point itself covered.
--   D. Tie-breaks in order: full margin; (C.BSV2_PLAN_APPROACH_COVER) no
--      new wall, then the wall covering the most squares of the tank's
--      approach; no new wall (out of range first,
--      then a standing wall or half wall reused); no forest wall (weak
--      cover: harvest, then build); the wall not on another hostile pill's
--      ray; shortest builder walk (gt); the point nearest the grid centre;
--      scan order. The wall must leave the tank a way off the pad.
-- others: other hostile pill threats ({mx,my} list) for the "other ray" rule.
-- Cached per pad and pill (BSV2_RAY_CACHE_KEYS keys); a cached plan stays
-- while every square on the rays keeps its class (terrain, mines, pills).
function M.plan(state, world, pill, bmx, bmy, others)
  if not M.exact_sim() then return nil end
  local rays = M.rays(state, pill.mx, pill.my, bmx, bmy)
  local sig = {}
  local function sign(rr)
    for k = 1, 25 do
      local r = rr[k]
      if r.sq then
        for _, sk in ipairs(r.sq) do
          sig[#sig + 1] = M.square_class(world, sk % 256, floor(sk / 256)) or "x"
        end
      end
      sig[#sig + 1] = "|"
    end
  end
  sign(rays)
  local okeys = {}
  for _, o in ipairs(others or {}) do
    if not (o.mx == pill.mx and o.my == pill.my) then
      okeys[#okeys + 1] = o.my * 256 + o.mx
      sign(M.rays(state, o.mx, o.my, bmx, bmy))
    end
  end
  sig[#sig + 1] = table.concat(okeys, ",")
  -- C.BSV2_PARK_BODY_FIT: the park pick reads the solid squares round the
  -- pad (walls, live pills), not only those on the rays.
  if C.BSV2_PARK_BODY_FIT then
    local solid = require("fast_setup")._solid_fn(world)
    local rs = {}
    for dy = -1, 1 do
      for dx = -1, 1 do
        rs[#rs + 1] = solid(bmx + dx, bmy + dy) and "S" or "o"
      end
    end
    sig[#sig + 1] = "#" .. table.concat(rs)
  end
  -- C.BSV2_PLAN_APPROACH_COVER: the plan depends on the tank's side of the pad
  if C.BSV2_PLAN_APPROACH_COVER then
    local ux, uy = M.approach_dir(state, bmx, bmy)
    sig[#sig + 1] = "^" .. tostring(ux) .. "," .. tostring(uy)
  end
  local skey = table.concat(sig)
  local key = ((pill.my * 256 + pill.mx) * 256 + bmy) * 256 + bmx
  local pc = state._bsv2_plans
  if not pc then pc = { n = 0, map = {} }; state._bsv2_plans = pc end
  local hit = pc.map[key]
  if hit and hit.sig == skey then return hit.walls, hit.pk end
  if not hit then
    if pc.n >= (C.BSV2_RAY_CACHE_KEYS or 8) then pc.map, pc.n = {}, 0 end
    pc.n = pc.n + 1
  end
  local walls, pk = M.plan_raw(state, world, pill, bmx, bmy, others, rays)
  pc.map[key] = { sig = skey, walls = walls, pk = pk }
  return walls, pk
end
local function ring(bmx, bmy, sk)
  local mx, my = sk % 256, floor(sk / 256)
  return math.max(abs(mx - bmx), abs(my - bmy)) == 1
end
M.ring = ring

-- C.BSV2_PLAN_APPROACH_COVER: the tank's side of pad (bmx,bmy), as a unit
-- step (ux,uy) in -1..1 (its octant: each axis rounded from the offset over
-- the larger axis). On the pad or its ring: the side kept from the last
-- call for this pad, else nil. No tank (state._last_info): nil.
-- state._last_info is the think's info (tankx, tanky in world units) or,
-- after the goal pick, its short copy (goals.lua: tmx, tmy squares).
function M.approach_dir(state, bmx, bmy)
  local li = state and state._last_info
  if not li then return nil end
  local tmx, tmy = li.tmx, li.tmy
  if not (tmx and tmy) and li.tankx and li.tanky then
    tmx, tmy = floor(li.tankx / 256), floor(li.tanky / 256)
  end
  if not (tmx and tmy) then return nil end
  local dx = tmx - bmx
  local dy = tmy - bmy
  local m = math.max(abs(dx), abs(dy))
  local A = state._bsv2_appr
  local pkey = bmy * 256 + bmx
  if m <= 1 then
    if A and A.key == pkey then return A.ux, A.uy end
    return nil
  end
  local ux, uy = floor(dx / m + 0.5), floor(dy / m + 0.5)
  state._bsv2_appr = { key = pkey, ux = ux, uy = uy }
  return ux, uy
end

-- The approach squares (straight in from side (ux,uy)) in the pill's range,
-- each with the set of squares its shell line from the pill centre
-- crosses (pill and target squares left out). A list of { sk, set }.
local function approach_lines(pill, bmx, bmy, ux, uy)
  local out = {}
  local R = C.PILL_FIRE_RANGE
  local pcx, pcy = pill.mx + 0.5, pill.my + 0.5
  for d = 1, 2 * R do
    local sx, sy = bmx + ux * d, bmy + uy * d
    local ex, ey = sx + 0.5 - pcx, sy + 0.5 - pcy
    if ex * ex + ey * ey <= R * R and not (sx == pill.mx and sy == pill.my) then
      local len = sqrt(ex * ex + ey * ey)
      local n = math.max(1, math.ceil(len * 16))
      local set = {}
      for s = 1, n - 1 do
        local f = s / n
        local qx, qy = floor(pcx + ex * f), floor(pcy + ey * f)
        if not (qx == pill.mx and qy == pill.my) and not (qx == sx and qy == sy) then
          set[qy * 256 + qx] = true
        end
      end
      out[#out + 1] = { sk = sy * 256 + sx, set = set }
    end
  end
  return out
end
M._approach_lines = approach_lines
function M.plan_raw(state, world, pill, bmx, bmy, others, rays)
  local cls = {}
  local function class_of(k)
    local c = cls[k]
    if c == nil then
      c = M.square_class(world, k % 256, floor(k / 256)) or false
      cls[k] = c
    end
    return c
  end
  -- per point: free (out of range or missed), or the ring squares its ray
  -- crosses, and a standing ring wall on it (reuse)
  local free, rsq, stand = {}, {}, {}
  for k = 1, 25 do
    local r = rays[k]
    if r.out or r.miss then free[k] = true
    else
      local l = {}
      for _, sk in ipairs(r.sq) do
        if ring(bmx, bmy, sk) then
          l[#l + 1] = sk
          if class_of(sk) == "stand" and not stand[k] then stand[k] = sk end
        end
      end
      rsq[k] = l
    end
  end
  -- other pills' rays (ring squares only, for the tie-break)
  local other_sq = {}
  for _, o in ipairs(others or {}) do
    if not (o.mx == pill.mx and o.my == pill.my) then
      local orr = M.rays(state, o.mx, o.my, bmx, bmy)
      for k = 1, 25 do
        if orr[k].sq then
          for _, sk in ipairs(orr[k].sq) do
            if ring(bmx, bmy, sk) then other_sq[sk] = true end
          end
        end
      end
    end
  end
  local function covered(k, w)
    if free[k] or stand[k] then return true end
    if not w then return false end
    for _, sk in ipairs(rsq[k]) do if sk == w then return true end end
    return false
  end
  -- covered in-grid neighbours of (i,j) with wall w; nb = in-grid neighbours
  local function margin(i, j, w)
    local m, nb = 0, 0
    for dj = -1, 1 do
      for di = -1, 1 do
        local ni, nj = i + di, j + dj
        if (di ~= 0 or dj ~= 0) and ni >= 0 and ni <= 4 and nj >= 0 and nj <= 4 then
          nb = nb + 1
          if covered(nj * 5 + ni + 1, w) then m = m + 1 end
        end
      end
    end
    return m, nb
  end
  local B = require("builder")
  local tcx, tcy = bmx + 0.5, bmy + 0.5
  local best, bt
  local function better(t, u)
    if not u then return true end
    for x = 1, #t do
      if t[x] ~= u[x] then return t[x] < u[x] end
    end
    return false
  end
  local walk_c, exit_c = {}, {}
  -- C.BSV2_PARK_BODY_FIT: 0 when the tank's body fits at grid point k with
  -- wall w (a ring square key, or nil) up, else 1. The engine's own test
  -- (fast_setup M.body_fit: a circle of the tank_hit_radius rule against
  -- the solid squares). Knob off: 0 for every point.
  local fit_rank = function() return 0 end
  if C.BSV2_PARK_BODY_FIT then
    local FS = require("fast_setup")
    local li = state and state._last_info
    local R = (li and li.rules and li.rules.tank_hit_radius) or C.TANK_HIT_RADIUS_WU or 112
    local solid0 = FS._solid_fn(world)
    local cache = {}
    fit_rank = function(k, w)
      local ck = k * 65536 + (w or 0)
      local r = cache[ck]
      if r == nil then
        local i, j = (k - 1) % 5, floor((k - 1) / 5)
        local _, _, wx, wy = M.grid_point(bmx, bmy, i, j)
        local solid = solid0
        if w then
          solid = function(mx, my) return (my * 256 + mx) == w or solid0(mx, my) end
        end
        r = FS.body_fit(wx, wy, R, solid) and 0 or 1
        cache[ck] = r
      end
      return r
    end
  end
  -- the candidate walls: every buildable ring square on any ray
  local cands, seen = {}, {}
  for k = 1, 25 do
    for _, sk in ipairs(rsq[k] or {}) do
      local c = class_of(sk)
      if not seen[sk] and (c == "can" or c == "forest" or c == "river") then
        seen[sk] = true
        local ex = exit_c[sk]
        if ex == nil then
          ex = B.base_shield_exit_ok(world, bmx, bmy, sk % 256, floor(sk / 256))
          exit_c[sk] = ex
        end
        if ex and c == "river" then ex = M.river_reach_ok(bmx, bmy, sk % 256, floor(sk / 256)) end
        if ex then cands[#cands + 1] = sk end
      end
    end
  end
  -- C.BSV2_PLAN_APPROACH_COVER: rank 3, minus the approach squares a new
  -- wall covers (more first); a point that needs no new wall ranks ahead
  -- of every new wall (-huge), as the old "new wall" rank put it. Knob off
  -- or no side known: 0 for all, the old pick.
  local appr = {}
  if C.BSV2_PLAN_APPROACH_COVER then
    local ux, uy = M.approach_dir(state, bmx, bmy)
    if ux then
      local lines = approach_lines(pill, bmx, bmy, ux, uy)
      for _, w in ipairs(cands) do
        local n = 0
        for _, L in ipairs(lines) do
          if L.sk ~= w and L.set[w] then n = n + 1 end
        end
        appr[w] = n
      end
    end
  end
  local NOWALL_APPR = C.BSV2_PLAN_APPROACH_COVER and -math.huge or 0
  for j = 0, 4 do
    for i = 0, 4 do
      local k = j * 5 + i + 1
      local cen = (i - 2) * (i - 2) + (j - 2) * (j - 2)
      if covered(k, nil) then
        local m, nb = margin(i, j, nil)
        local need = stand[k] and 1 or 0
        if not free[k] then need = 1 end
        local t = { m == 8 and 0 or 1, 8 - m, NOWALL_APPR, 0, need, 0, 0, 0, cen, k }
        if better(t, bt) then best, bt = { i = i, j = j, w = nil, m = m, nb = nb }, t end
      end
      for _, w in ipairs(cands) do
        if covered(k, w) then
          local m, nb = margin(i, j, w)
          local wk = walk_c[w]
          if not wk then wk = M.walk_gt(tcx, tcy, w % 256, floor(w / 256)); walk_c[w] = wk end
          local cw = class_of(w)
          local t = { m == 8 and 0 or 1, 8 - m, -(appr[w] or 0), 1, 0, (cw == "forest" or cw == "river") and 1 or 0,
                      other_sq[w] and 1 or 0, wk, cen, k }
          if better(t, bt) then best, bt = { i = i, j = j, w = w, m = m, nb = nb }, t end
        end
      end
    end
  end
  if not best then return nil end
  -- C.BSV2_PARK_BODY_FIT: the walls stay as picked; a park point the tank's
  -- body cannot reach moves to the best covered point (same wall) where it
  -- fits, by the same ranks (margin, then nearest the centre). None: kept.
  if C.BSV2_PARK_BODY_FIT and fit_rank(best.j * 5 + best.i + 1, best.w) ~= 0 then
    local fb, ft
    for j = 0, 4 do
      for i = 0, 4 do
        local k = j * 5 + i + 1
        if covered(k, best.w) and fit_rank(k, best.w) == 0 then
          local m, nb = margin(i, j, best.w)
          local t = { m == 8 and 0 or 1, 8 - m, (i - 2) * (i - 2) + (j - 2) * (j - 2), k }
          if better(t, ft) then fb, ft = { i = i, j = j, w = best.w, m = m, nb = nb }, t end
        end
      end
    end
    if fb then best = fb end
  end
  -- The record.
  local e, step = grid_es()
  local cov, ncov = 0, 0
  for k = 1, 25 do
    if covered(k, best.w) then cov = bit.bor(cov, bit.lshift(1, k - 1)); ncov = ncov + 1 end
  end
  local tx, ty, wx, wy = M.grid_point(bmx, bmy, best.i, best.j)
  local pk = { v2 = true, i = best.i, j = best.j, cov = cov, ncov = ncov, nb = best.nb,
               margin = best.m, bmx = bmx, bmy = bmy, pmx = pill.mx, pmy = pill.my, wmask = 0,
               e = e, step = step, n = 25, tx = tx, ty = ty, wx = wx, wy = wy }
  -- every wall square the cover of the park point and its neighbours counts
  local wsq, wset = {}, {}
  for dj = -1, 1 do
    for di = -1, 1 do
      local ni, nj = best.i + di, best.j + dj
      if ni >= 0 and ni <= 4 and nj >= 0 and nj <= 4 then
        local k = nj * 5 + ni + 1
        local sk = (not free[k]) and (stand[k] or (covered(k, best.w) and best.w)) or nil
        if sk and not wset[sk] then
          wset[sk] = true
          wsq[#wsq + 1] = { mx = sk % 256, my = floor(sk / 256) }
        end
      end
    end
  end
  pk.wsq = wsq
  -- C.BSV2_PARK_BODY_FIT: whether the tank's body fits at the park point.
  if C.BSV2_PARK_BODY_FIT then pk.fit = (fit_rank(best.j * 5 + best.i + 1, best.w) == 0) end
  -- out: the park point and its neighbours need no wall (out of range or
  -- missed). free: no shell from this pill reaches any grid point.
  pk.out = (#wsq == 0) or nil
  local all = true
  for k = 1, 25 do
    if not free[k] then all = false; break end
  end
  pk.free = all or nil
  local walls = {}
  if best.w then
    walls[1] = { mx = best.w % 256, my = floor(best.w / 256) }
    pk.forest = class_of(best.w) == "forest" or nil
    pk.river = class_of(best.w) == "river" or nil
    pk.walk = walk_c[best.w]
    pk.appr = appr[best.w]   -- C.BSV2_PLAN_APPROACH_COVER: approach squares covered
  end
  return walls, pk
end

-- Cover forest (item 4): the forest squares the live plan counts as cover
-- or will harvest then build on. No harvest path may cut them, except the
-- schedule's own "clear" order (state._bsv2_clear_ok).
function M.protect(state, pk)
  local set = {}
  if pk and pk.wsq then
    for _, w in ipairs(pk.wsq) do set[w.my * 256 + w.mx] = true end
  end
  state._bsv2_protect = set
end
function M.farm_blocked(state, cmd)
  local set = state._bsv2_protect
  if not (set and cmd and cmd.action == BUILDMODE_FARM) then return false end
  local k = cmd.y * 256 + cmd.x
  if not set[k] then return false end
  local ok = state._bsv2_clear_ok
  if ok and ok == k then return false end
  return true
end

-- ── G2: tracking ──
-- Persistent per square (item: hit count lost after replan/new pad):
-- state._bsv2_hits[key] = n hits taken (0..4), -1 = a half wall with an
-- unknown count. Kept across a replan and a new pad; the terrain corrects it.
local function hits_tab(state)
  local h = state._bsv2_hits
  if not h then h = {}; state._bsv2_hits = h end
  return h
end
M.hits_tab = hits_tab

-- Hits left on a standing square: full wall BSV2_WALL_LIFE; half wall
-- life - n; unknown half wall: 1 (the worst case).
function M.hits_left(state, mx, my)
  local tt = U.ttype(mx, my)
  if tt == C.T_BUILDING then return C.BSV2_WALL_LIFE end
  if tt == C.T_HALFBUILD then
    local n = hits_tab(state)[my * 256 + mx]
    if not n or n < 1 then return 1 end
    return math.max(1, C.BSV2_WALL_LIFE - n)
  end
  if tt == C.T_FOREST then return 1 end
  return 0
end

-- The square a pill shell at the tank (wx,wy) ends on now: the first wall,
-- half wall or forest on its walk before the tank, as key, plus the flight
-- ticks to it; nil key = it lands on the tank (flight to the tank).
function M.land_square(pmx, pmy, wx, wy)
  if not M.exact_sim() then return nil, nil end
  local ox, oy = pmx * 256 + 128, pmy * 256 + 128
  local tiles = cpf.simulate_shot_with_tanks(ox, oy, wx, wy, cpf.SHOT_PILL, 0,
    { { wx = wx, wy = wy, player_num = 0 } }, 255)
  -- flight: distance / SHELL_SPEED a tick (pt2_start.flight_ticks)
  local spd = C.SHELL_SPEED or 32
  for t = 1, #tiles do
    local tl = tiles[t]
    if tl.hit_type == cpf.SHOT_HIT_TANK then break end
    if not (tl.mx == pmx and tl.my == pmy) then
      local tt = U.ttype(tl.mx, tl.my)
      if tt == C.T_BUILDING or tt == C.T_HALFBUILD or tt == C.T_FOREST then
        local dx, dy = tl.mx * 256 + 128 - ox, tl.my * 256 + 128 - oy
        return tl.my * 256 + tl.mx, math.max(1, math.ceil(sqrt(dx * dx + dy * dy) / spd))
      end
    end
  end
  local dx, dy = wx - ox, wy - oy
  return nil, math.max(1, math.ceil(sqrt(dx * dx + dy * dy) / spd))
end

-- C.BASE_SHIELD_HIT_ON_LINE (2026-12-11): the pad's ring squares (one step
-- from the pad, M.ring) that a shell from the pill at (pmx,pmy) to the
-- tank at (wx,wy) (world units) flies over before it hits the tank, in
-- flight order. This is the M.rays walk, to one point. A wall on one of
-- them stops that shell; a wall on any other ring square does not.
-- Returns nil when there is no engine-exact shell walk (M.exact_sim), and
-- an empty list when the shell misses the tank or crosses no ring square.
function M.ring_on_line(pmx, pmy, bmx, bmy, wx, wy)
  if not M.exact_sim() then return nil end
  local tiles = cpf.simulate_shot_with_tanks(pmx * 256 + 128, pmy * 256 + 128, wx, wy,
    cpf.SHOT_PILL, 0, { { wx = wx, wy = wy, player_num = 0 } }, 255)
  local out, seen, hit = {}, {}, false
  for t = 1, #tiles do
    local tl = tiles[t]
    if tl.hit_type == cpf.SHOT_HIT_TANK then hit = true; break end
    local sk = tl.my * 256 + tl.mx
    if not seen[sk] and not (tl.mx == pmx and tl.my == pmy) and ring(bmx, bmy, sk) then
      seen[sk] = true
      out[#out + 1] = sk
    end
  end
  if not hit then return {} end
  return out
end

-- ── C.BSV2_OTHER_SHELLS (2026-12-11, arenas ex13_harvest_off / _helm) ──
-- Shells that are not the shield pill's: an ally charging the pill from
-- behind the pad, an enemy tank far off, our own. The pill rhythm (M.track
-- below) counts only the pill's fires, but these shells land on the ring
-- wall and on the tank too (ex13_harvest_off: an ally's shells took the
-- half wall 3 hits in 64 engine ticks between two pill fires; HELM: the
-- tank died on the pad from them). A player sees them on screen: each
-- visible OBJECT_SHOT not from a pill (owner 255) is flown on (SHELL_SPEED
-- a think along its angle, its remaining life, as quick_repair
-- shells_on_blocker) to where it ends: our tank's hit circle
-- (TANK_HIT_RADIUS_WU; not our own shell), a ring wall square, or any other
-- wall or live pill (then it is not ours to count). Its end tick (now +
-- moves) is kept; the same shell is matched the next think by owner, angle
-- and end within BSV2_FIRE_SAME_GT. When it is no longer seen at its end
-- tick it landed:
--   on a ring half wall: one more hit (as a pill landing; a full wall's
--     first hit is the half wall seen, so it is not counted here);
--   on the tank: a non-pill tank hit; the gap of the last two is its
--     interval (v.oth_iv), and the armour drop it makes is not the pill's
--     landing (v.hit_tank, the rebuild timing).
-- Returns kind ("tank" / "wall"), key, moves; or nil.
function M.other_shell_end(world, info, S, ob)
  local life = ob.life
  local N = C.LGM_SHELL_PREDICT_TICKS or 63
  local moves = (type(life) == "number" and life >= 0 and life <= N) and life or N
  local vx =  U.bsin_f(ob.angle or 0) * C.SHELL_SPEED
  local vy = -U.bcos_f(ob.angle or 0) * C.SHELL_SPEED
  local sx, sy = ob.x + 0.0, ob.y + 0.0
  local own = (ob.owner ~= nil and ob.owner == info.player_number)
  local R2 = (C.TANK_HIT_RADIUS_WU or 112) ^ 2
  local tx, ty = info.tankx, info.tanky
  for t = 1, moves do
    sx, sy = sx + vx, sy + vy
    if sx < 0x100 or sx > 0xFEFF or sy < 0x100 or sy > 0xFEFF then return nil end
    if not own and tx then
      local dx, dy = sx - tx, sy - ty
      if dx * dx + dy * dy <= R2 then return "tank", nil, t end
    end
    local smx, smy = floor(sx / 256), floor(sy / 256)
    local tt = U.ttype(smx, smy)
    if tt == C.T_BUILDING or tt == C.T_HALFBUILD then
      local k = smy * 256 + smx
      for _, w in ipairs(S.walls) do
        if w.mx == smx and w.my == smy then return "wall", k, t end
      end
      return nil
    end
    local lst = world and world.pill_at and world.pill_at[smy * 256 + smx]
    if lst then
      for i = 1, #lst do
        local p = lst[i].pill
        if p and (p.health or 0) > 0 and not p.in_tank then return nil end
      end
    end
  end
  return nil
end

-- One think of the watch (C.BSV2_OTHER_SHELLS). v = S.v2. Returns the tick
-- of a non-pill tank hit counted this think (nil: none).
function M.watch_other_shells(state, world, info, S, v, now)
  local pend = v.oth_pend
  if not pend then pend = {}; v.oth_pend = pend end
  local same = C.BSV2_FIRE_SAME_GT or 3
  local OS = rawget(_G, "OBJECT_SHOT") or 1
  for _, ob in ipairs(info.objects or {}) do
    if ob.type == OS and (ob.owner or 255) ~= 255 and ob.x and ob.y then
      local kind, k, t = M.other_shell_end(world, info, S, ob)
      if kind then
        local T = now + t
        local hit
        for _, p in ipairs(pend) do
          if p.seen ~= now and p.owner == ob.owner and p.angle == (ob.angle or 0)
             and p.kind == kind and p.k == k and abs(p.T - T) <= same then
            hit = p; break
          end
        end
        if not hit then
          hit = { owner = ob.owner, angle = ob.angle or 0, kind = kind, k = k }
          pend[#pend + 1] = hit
        end
        hit.T, hit.seen = T, now
        hit.tt = k and U.ttype(k % 256, floor(k / 256)) or nil
      end
    end
  end
  local H = hits_tab(state)
  local tank_hit
  for i = #pend, 1, -1 do
    local p = pend[i]
    if p.seen ~= now then
      table.remove(pend, i)
      if now >= p.T - same then
        if p.kind == "wall" then
          -- counted only on a half wall seen half at its last sighting
          local n = H[p.k]
          if p.tt == C.T_HALFBUILD and n and n >= 1 then
            H[p.k] = math.min(C.BSV2_WALL_LIFE - 1, n + 1)
          end
          if v.ow1 and p.T - v.ow1 >= (C.BSV2_IV_MIN or 6) then v.ow_iv = p.T - v.ow1 end
          if not v.ow1 or p.T > v.ow1 + same then v.ow1 = p.T end
          M.log(state, "other_wall", string.format("from=p%s wall=(%d,%d) at=%d hits=%s iv=%s",
            tostring(p.owner), p.k % 256, floor(p.k / 256), p.T, tostring(H[p.k]), tostring(v.ow_iv)))
        else
          if v.ot1 and p.T - v.ot1 >= (C.BSV2_IV_MIN or 6) then v.ot_iv = p.T - v.ot1 end
          if not v.ot1 or p.T > v.ot1 + same then v.ot1 = p.T end
          -- the last landing, with whether an armour drop was put on it
          v.otl = { T = p.T, used = p.used }
          tank_hit = p.T
          M.log(state, "other_tank", string.format("from=p%s at=%d iv=%s",
            tostring(p.owner), p.T, tostring(v.ot_iv)))
        end
      end
    end
  end
  return tank_hit
end

-- Is a non-pill shell landing on the tank now (counted, or still seen with
-- its end) within BSV2_FIRE_SAME_GT? An armour drop then is its hit.
-- Returns that landing's record (nil: none). One landing explains one
-- drop only (its `used` flag): a pill shell landing a tick or two after an
-- ally's (ex14_harvs_on t=3065/3068) is still the pill's landing.
function M.other_tank_landing_near(v, now)
  local same = C.BSV2_FIRE_SAME_GT or 3
  if v.otl and not v.otl.used and abs(now - v.otl.T) <= same then return v.otl end
  for _, p in ipairs(v.oth_pend or {}) do
    if p.kind == "tank" and not p.used and abs(p.T - now) <= same then return p end
  end
  return nil
end

-- The interval (gt) of the non-pill shells landing on the tank (kind
-- "tank") or on the ring wall ("wall") while they come (the last within 3
-- of its intervals, as M.firing for the pill); nil: none coming, or knob
-- off.
function M.other_iv(S, kind, now)
  if not C.BSV2_OTHER_SHELLS then return nil end
  local v = S and S.v2
  if not v then return nil end
  local iv, last
  if kind == "tank" then iv, last = v.ot_iv, v.ot1 else iv, last = v.ow_iv, v.ow1 end
  if not (iv and last) or now - last > 3 * iv then return nil end
  return iv
end

-- C.BSV2_REPAIR_AT_ONCE: does a shell from pill p aimed at our tank land
-- on the wall square k in its fire tick? It starts M.shell_lead steps out
-- (quick_repair.shell_on_square, first tick 0). Pill at (101,132), wall
-- (101,131): yes.
function M.lands_at_fire(p, info, k, x)
  local QR = require("quick_repair")
  local gx, gy = p.mx + 0.5, p.my + 0.5
  local ax, ay = info.tankx / 256 - gx, info.tanky / 256 - gy
  local al = sqrt(ax * ax + ay * ay)
  if al < 0.01 then return false end
  local range = ((x and x.pill_range) or 2048) / 256
  local a = QR.shell_on_square(gx, gy, ax / al, ay / al, k % 256, floor(k / 256), 0, range,
    QR.shell_lead(info))
  return a == 0
end

-- Each tick while the loop runs (S = state._bss). Fire ticks of the shield
-- pill (quick_repair.pill_next_fire: its youngest visible shell, or heard
-- fire); a new fire is a landing on the square the shell ends on now (one
-- more hit there) or on the tank. The measured interval is the gap of the
-- last two fires (BSV2_IV_MIN..pill_attack_ticks; a longer gap is a missed
-- fire). Terrain corrects the counts: a full wall = 0 hits, a half wall with
-- 0 = unknown, no wall = no record.
function M.track(state, world, info, S, now, x)
  local v = S.v2
  if not v then v = { land = {}, farm_trips = 0 }; S.v2 = v end
  v.land = v.land or {}
  v.t0 = v.t0 or now
  -- The pad loop takes over from shield_first's count of the same pill
  -- (SHIELD_WALL_BEFORE_PAD, the walls up before the pad): it starts with
  -- that fire history, or it counts the last fire on the wall again.
  local U0 = state._swf_use
  if not v.f1 and not v.handed and U0 and U0 ~= S and U0.v2 and U0.v2.f1 and S.pill
     and U0.pill and U0.pill.mx == S.pill.mx and U0.pill.my == S.pill.my then
    local h = U0.v2
    v.f0, v.f1, v.iv, v.iv_t, v.last_k = h.f0, h.f1, h.iv, h.iv_t, h.last_k
    for k, t in pairs(h.land or {}) do v.land[k] = v.land[k] or t end
  end
  v.handed = true
  -- C.BSV2_OTHER_SHELLS: non-pill shells on the ring wall and the tank.
  local oth = nil
  if C.BSV2_OTHER_SHELLS then
    M.watch_other_shells(state, world, info, S, v, now)
    oth = M.other_tank_landing_near(v, now)
  end
  -- A seen tank hit: the armour dropped while the pill fires. The engine's
  -- landing on the tank, seen the tick it happens (the predicted v.land_tank
  -- can be off by the fire-detect lag). The build gate opens on it.
  -- C.BSV2_OTHER_SHELLS: a drop from a non-pill shell landing now is not
  -- the pill's landing.
  local arm = info.armour
  if oth and arm and v.arm_prev and arm < v.arm_prev then
    oth.used = true
    M.log(state, "hit_other", string.format("armour=%d->%d", v.arm_prev, arm))
  elseif arm and v.arm_prev and arm < v.arm_prev and v.f1
     and now - v.f1 <= (x.pill_attack_ticks or 100) then
    v.hit_tank = now
    M.log(state, "hit", string.format("armour=%d->%d", v.arm_prev, arm))
  end
  v.arm_prev = arm
  local H = hits_tab(state)
  for _, w in ipairs(S.walls) do
    local k, tt = w.my * 256 + w.mx, U.ttype(w.mx, w.my)
    if tt == C.T_BUILDING then H[k] = 0
    elseif tt == C.T_HALFBUILD then
      -- full wall seen (0), now half: its first hit landed (1). Never seen
      -- full: unknown (-1).
      if H[k] == 0 then
        H[k] = 1
        -- C.BSV2_REPAIR_AT_ONCE: the tick the first hit was seen
        if C.BSV2_REPAIR_AT_ONCE then v.half_at = v.half_at or {}; v.half_at[k] = now end
      elseif not H[k] then H[k] = -1 end
    elseif tt ~= C.T_FOREST then H[k] = nil end
  end
  if not S.pill then return end
  local p
  for _, pt in ipairs(state.perc and state.perc.pill_threats or {}) do
    if pt.pill.mx == S.pill.mx and pt.pill.my == S.pill.my then p = pt.pill; break end
  end
  if not p then return end
  local _, _, last = require("quick_repair").pill_next_fire(p, info, now, x)
  if last and (not v.f1 or last > v.f1 + (C.BSV2_FIRE_SAME_GT or 3)) then
    v.f0, v.f1 = v.f1, last
    if v.f0 then
      local iv = v.f1 - v.f0
      if iv >= (C.BSV2_IV_MIN or 6) and iv <= (x.pill_attack_ticks or 100) then
        v.iv, v.iv_t = iv, now
      end
    end
    local k, fl = M.land_square(p.mx, p.my, info.tankx, info.tanky)
    if fl then
      if k then
        v.land[k] = v.f1 + fl
        -- Counted at the fire (the hit is in flight), only on a half wall:
        -- a full wall's first hit is counted when the half wall is seen
        -- (above). Counting it here was lost: the full wall reset it to 0
        -- the next tick, so the half wall read "unknown" and was repaired
        -- after hit 2.
        local n = H[k]
        -- C.BSV2_REPAIR_AT_ONCE: a shell that lands in its fire tick (the
        -- pill beside the wall: it starts shell_start_add steps out) is
        -- seen with the full wall already half; that hit is the 1 just
        -- counted above, not one more.
        local same = C.BSV2_REPAIR_AT_ONCE and v.half_at and v.half_at[k] == now
          and M.lands_at_fire(p, info, k, x)
        if n and n >= 1 and not same and U.ttype(k % 256, floor(k / 256)) == C.T_HALFBUILD then
          H[k] = math.min(C.BSV2_WALL_LIFE - 1, n + 1)
        end
        v.last_k = k
      else
        v.land_tank = v.f1 + fl
        v.last_k = nil
      end
      M.log(state, "land", string.format("pill=(%d,%d) fire=%d on=%s at=%d iv=%s hits=%s",
        p.mx, p.my, v.f1, k and string.format("(%d,%d)", k % 256, floor(k / 256)) or "tank",
        v.f1 + fl, tostring(v.iv), k and tostring(H[k]) or "-"))
    end
  end
end

-- The pill interval to plan with: measured (overrides the anger model), or
-- the model at the pill's anger now. Second value: true when measured.
function M.interval(state, S, x, now)
  local v = S and S.v2
  if v and v.iv then return v.iv, true end
  local p
  for _, pt in ipairs(state.perc and state.perc.pill_threats or {}) do
    if S and S.pill and pt.pill.mx == S.pill.mx and pt.pill.my == S.pill.my then p = pt.pill; break end
  end
  if not p then return x.pill_attack_ticks or 100, false end
  local PA = require("pt2_attack")
  return require("pt2_kill_lock").pill_reload(PA.anger_now(p, now), x), false
end

-- Is the pill firing now (a fire seen within 3 intervals)?
local function firing(S, I, now)
  local v = S.v2
  return v and v.f1 and now - v.f1 <= 3 * I
end

-- The hit after which a half wall is repaired at pill interval I (gt):
-- BSV2_REPAIR_AT_HITS (4: 1 hit left; one builder trip brings the wall back
-- to full, and the man walks on the wall square as fast as on road) when
-- I >= BSV2_REPAIR_LATE_MIN_IV leaves time for the repair before the next
-- landing; else BSV2_REPAIR_AT_HITS_SHORT (3: one spare hit). I nil: the
-- short rule.
-- C.BSV2_REPAIR_ONE_LEFT on: always BSV2_REPAIR_AT_HITS (the builder needs
-- only one gap between landings long enough for his trip, and repairing
-- every 3 hits costs 1/3 more trips out on the wall square).
function M.repair_at_hits(I)
  if C.BSV2_REPAIR_ONE_LEFT then return C.BSV2_REPAIR_AT_HITS end
  if I and I >= C.BSV2_REPAIR_LATE_MIN_IV then return C.BSV2_REPAIR_AT_HITS end
  return C.BSV2_REPAIR_AT_HITS_SHORT
end

-- Our builder-order delay in gt: info.ping_ms (our round trip, as a human
-- sees it on screen; braincore.c, 0 / nil for a bot inside the server)
-- split as the engine does (botLagSplitFrames, bot_manager.c): (ping + 10)
-- / 20 engine ticks in all, the view's age plus the order's trip. The same
-- lag BUILDER_HOLD_UNDER_PILL_FIRE uses (danger.lua pill_shot_predict).
-- Not lgm_aim's key delay D: our own tank is predicted on a client, so D
-- stays 1 under lag (arena ex9_lag_on, -brain-lag-ms 200: D = 1), while
-- the builder is not predicted.
function M.lag_gt(info)
  local ping = info and tonumber(info.ping_ms) or 0
  if ping <= 0 then return 0 end
  return math.floor((ping + 10) / 20)
end

-- The shortest pill interval (gt) at which a half wall is repaired in
-- place. C.BSV2_REPAIR_ONE_LEFT on: the trip's need on the wall square,
-- from the gate's own numbers: step on up to BSV2_STEP_ON_HI after a
-- landing, BSV2_ONSQUARE_GT on the square (build time plus the step on and
-- off), the fire-detect lag BSV2_FIRE_SAME_GT, plus our order delay
-- M.lag_gt (the man steps on that much later than the gate planned). With
-- lag 0: 2 + 35 + 3 = 40. Heavy lag makes the need larger than the
-- interval, and then there is no repair (as under the old fixed gate).
-- Off: the fixed BSV2_REPAIR_MIN_IV (45).
function M.repair_min_iv(info)
  if not C.BSV2_REPAIR_ONE_LEFT then return C.BSV2_REPAIR_MIN_IV end
  return C.BSV2_STEP_ON_HI + C.BSV2_ONSQUARE_GT + C.BSV2_FIRE_SAME_GT + M.lag_gt(info)
end

-- Repair needed on a half wall (hit repair_at_hits(I)+, or unknown).
-- C.BSV2_REPAIR_AT_ONCE: from one hit before (M.gate sends only when the
-- man steps on just after the landing of hit repair_at_hits(I)).
function M.needs_repair(state, mx, my, I)
  if U.ttype(mx, my) ~= C.T_HALFBUILD then return false end
  local n = hits_tab(state)[my * 256 + mx]
  local R = M.repair_at_hits(I)
  if C.BSV2_REPAIR_AT_ONCE then R = R - 1 end
  return n == nil or n < 0 or n >= R
end

-- The send gate for a build order to w (kind: repair, clear, build,
-- rebuild). Returns true, or false and the reason.
function M.gate(state, world, info, S, w, kind, now, x)
  local I = M.interval(state, S, x, now)
  local v = S.v2
  if not firing(S, I, now) then
    -- No fire seen yet this shield, the tank in the pill's line: the pill
    -- may be reloading. Hold a build up to one interval from the loop
    -- start for the first fire, then time from it (c_far Dec 6: the man
    -- walked out before the first shot and died on the wall square).
    if (kind == "build" or kind == "rebuild" or kind == "road") and v and not v.f1 and v.t0 and now - v.t0 < I
       and not (S.pill and M.land_square(S.pill.mx, S.pill.my, info.tankx, info.tanky)) then
      return false, string.format("first_fire wait=%d iv=%d", I - (now - v.t0), I)
    end
    return true
  end
  local tx, ty = info.tankx / 256, info.tanky / 256
  local walk = M.walk_gt(tx, ty, w.mx, w.my)
  local k = w.my * 256 + w.mx
  if kind == "repair" or kind == "clear" then
    local min_iv = M.repair_min_iv(info)
    if I < min_iv then return false, string.format("iv=%d<%d lag=%d", I, min_iv, M.lag_gt(info)) end
    local L = v.land[k]
    if not L then return false, "no_landing_seen" end
    local r = (now + walk - L) % I
    if r < C.BSV2_STEP_ON_LO or r > C.BSV2_STEP_ON_HI then
      return false, string.format("gap r=%d walk=%d iv=%d", r, walk, I)
    end
    -- C.BSV2_REPAIR_AT_ONCE: the hits on the wall at the landing the man
    -- steps on after (the count n holds the landing at L; each interval
    -- after it is one more). A repair steps on after the landing of hit
    -- repair_at_hits(I) (sent before it lands, when need be); never after
    -- a landing that leaves the wall rubble (a late send: wait in the tank).
    if C.BSV2_REPAIR_AT_ONCE and kind == "repair" then
      local n = hits_tab(state)[k]
      if n and n >= 0 then
        local nA = n + floor((now + walk - L) / I)
        local R = M.repair_at_hits(I)
        if nA < R then
          return false, string.format("early hits_at_step=%d<%d r=%d walk=%d iv=%d", nA, R, r, walk, I)
        end
        if nA >= C.BSV2_WALL_LIFE then
          return false, string.format("late hits_at_step=%d>=%d r=%d walk=%d iv=%d", nA, C.BSV2_WALL_LIFE, r, walk, I)
        end
      end
    end
    return true
  end
  -- build / rebuild: when the tank is exposed, go the tick after a landing
  -- on it, clear of the burst before the next, and off the new wall square
  -- before the next shell lands on it.
  local lk = S.pill and M.land_square(S.pill.mx, S.pill.my, info.tankx, info.tanky)
  if lk then return true end
  -- The wall square has no wall, so the pill's shells land on the tank (or
  -- on the square): the latest landing by now opens the window, whichever
  -- we have: predicted on the tank, a seen tank hit (track), or on the work
  -- square. A predicted landing still ahead does not count.
  local function later(a, b2)
    if b2 and b2 <= now and (not a or b2 > a) then return b2 end
    return a
  end
  local L = later(later(later(nil, v.land_tank), v.hit_tank), v.land[k])
  if not L then return false, "no_landing_seen" end
  local since = now - L
  -- Quiet: no shell has landed for a whole interval (the pill misses its
  -- fires on us, or turned to another target): no landing to time from.
  -- Go now when the walk and the work fit in one interval (the old
  -- base_shield sent at once).
  if since > I + C.BSV2_STEP_ON_HI then
    if walk + C.BSV2_ONSQUARE_GT <= I then return true end
    return false, string.format("quiet walk=%d+%d>%d", walk, C.BSV2_ONSQUARE_GT, I)
  end
  if since < C.BSV2_STEP_ON_LO or since > C.BSV2_STEP_ON_HI then
    return false, string.format("after_landing since=%d", since)
  end
  local left = I - since
  local tc = M.clear_gt(tx, ty, S.bmx, S.bmy, w.mx, w.my)
  if not tc or tc > left - 1 then return false, string.format("burst clear=%s left=%d", tostring(tc), left) end
  if walk + C.BSV2_ONSQUARE_GT > left then
    return false, string.format("on_square walk=%d+%d>%d", walk, C.BSV2_ONSQUARE_GT, left)
  end
  return true
end

-- C.BSV2_SHOVE_PARK_REF (2026-12-11, arena ex13_harvest_off): the front
-- wall for the shield's life, judged where the tank parks, not where a hit
-- shoved it. A shell hit (an ally's shell on the pad, or a pill shell)
-- pushes the tank off the covered point; steering drives it back
-- (steering.lua bsc_park_target), but meanwhile the pill's ray from the
-- tank misses the wall, and the harvest took "no wall standing" and went
-- out with no gap check. Order: the wall on the ray to the tank; else the
-- wall on the ray to the plan's park point (S.park); else (no park point)
-- the standing plan wall with the fewest hits left. Returns the key, or nil
-- (no wall stands). Knob off: the ray to the tank only.
function M.front_ref(state, S, info)
  local k = M.land_square(S.pill.mx, S.pill.my, info.tankx, info.tanky)
  if k or not C.BSV2_SHOVE_PARK_REF then return k end
  local pk = S.park
  if pk and pk.wx and pk.wy then
    return M.land_square(S.pill.mx, S.pill.my, pk.wx, pk.wy)
  end
  local best, bl
  for _, w in ipairs(S.walls or {}) do
    local l = M.hits_left(state, w.mx, w.my)
    local tt = U.ttype(w.mx, w.my)
    if l > 0 and (tt == C.T_BUILDING or tt == C.T_HALFBUILD) and (not bl or l < bl) then
      best, bl = w.my * 256 + w.mx, l
    end
  end
  return best
end

-- Hits left on the shield in front of the tank now (every standing square
-- on its ray), and the front square key (nil: the tank is exposed).
-- ref: true = the shield's life for the refuel (M.front_ref: the park point
-- when a hit shoved the tank off it, C.BSV2_SHOVE_PARK_REF); nil = where
-- the tank is now (where the next pill shell lands: the exit estimate).
function M.shield_left(state, S, info, ref)
  if not (S and S.pill) then return 0, nil end
  local k
  if ref then k = M.front_ref(state, S, info)
  else k = M.land_square(S.pill.mx, S.pill.my, info.tankx, info.tanky) end
  if not k then return 0, nil end
  local n = 0
  for _, w in ipairs(S.walls) do
    n = n + M.hits_left(state, w.mx, w.my)
  end
  local f = M.hits_left(state, k % 256, floor(k / 256))
  if n < f then n = f end
  return n, k
end

-- The tick the front wall's next repair is due: the landing of hit
-- repair_at_hits(I) on it (M.needs_repair). L = the latest landing tick on
-- the square (v.land, set at the fire); n = the hits counted (a half wall
-- counts the shell in flight at its fire; a full wall counts its first hit
-- only when seen half, so a shell in flight at a full wall is hit 1).
-- Returns due, R, n (nil: no front wall).
function M.repair_due(state, S, info, now, x)
  local _, k = M.shield_left(state, S, info, true)
  if not k then return nil end
  local I = M.interval(state, S, x, now)
  local R = M.repair_at_hits(I)
  local v = S.v2 or {}
  local L = v.land and v.land[k]
  local tt = U.ttype(k % 256, floor(k / 256))
  local n
  if tt == C.T_HALFBUILD then
    n = hits_tab(state)[k]
    if not n or n < 0 then return now, R, -1 end   -- unknown count: due now
  elseif tt == C.T_BUILDING then
    n = (L and L > now) and 1 or 0
  else
    return now, R, 0                                -- forest front: no repair timing
  end
  if n >= R then return now, R, n end
  return (L or now) + (R - n) * I, R, n
end

-- C.BASE_SHIELD_V2_SCHED harvest in the gap between wall jobs: up to
-- BSV2_FARM_TRIPS trips per gap (a gap starts when the builder is back from
-- a build or repair). The trip (walk out + BSV2_HARVEST_GT + LGM build time
-- + walk back) must end before the repair walk must start: the repair is
-- due at M.repair_due; the builder must leave walk_rep before due +
-- BSV2_STEP_ON_LO; less BSV2_FARM_SPARE_GT. Pill not firing: no timing.
-- Returns ok, why, and the trip and gap gt.
function M.farm_ok(state, S, info, fc, now, x)
  local v = S.v2 or {}
  if (v.gap_farms or 0) >= C.BSV2_FARM_TRIPS then return false, "gap_trips" end
  local I = M.interval(state, S, x, now)
  local tx, ty = info.tankx / 256, info.tanky / 256
  local trip = 2 * M.walk_gt(tx, ty, fc.mx, fc.my) + C.BSV2_HARVEST_GT + (x.lgm_build_ticks or 20)
  if not firing(S, I, now) then return true, nil, trip, nil end
  local due, R, n = M.repair_due(state, S, info, now, x)
  if not due then return true, nil, trip, nil end
  local _, k = M.shield_left(state, S, info, true)
  local walk_rep = M.walk_gt(tx, ty, k % 256, floor(k / 256))
  local gap = due + C.BSV2_STEP_ON_LO - walk_rep - now - C.BSV2_FARM_SPARE_GT
  if trip > gap then
    return false, string.format("gap trip=%d>gap=%d due=%d hit=%d/%d iv=%d", trip, gap, due, n, R, I), trip, gap
  end
  return true, nil, trip, gap
end

-- ── G3: stay or leave ──
-- Returns nil (stay) or the reason to leave. S may be nil (no plan).
-- barm: base armour, raw engine units (nil = unknown). The per-tick base
-- item reads /5 (bases.c basesGetBrainBaseItem); M.base_armour converts.
function M.base_armour(info)
  if info.base and info.base.armour then
    return U.base_armour_raw_from_info(info.base.armour)
  end
  return nil
end
-- C.BSV2_EXPOSED_REBUILD_FIT (2026-12-11, arenas ex12_iv42_on /
-- ex12_lagr_on): can a rebuild of the plan's wall pass the send gate
-- (M.gate) at pill interval I? The exposed tank stayed on the bare pad
-- because the plan had a wall to build and the builder lived, while the gate
-- refused every gap (t=616 "rebuild why=gate quiet walk=15+35>42") until a
-- pill shell killed it (t=736). Fits when: the pill is not firing (the gate
-- opens); no plan wall is missing (every one stands: the tank only has to
-- park behind it); or I >= M.repair_min_iv(info) (the builder's need on a
-- wall square, with our order delay) and either a missing square is a
-- forest (its clear goes through the repair gate, which that I passes) or
-- the walk to a missing square plus BSV2_ONSQUARE_GT fits in the gap after a
-- landing (I - BSV2_STEP_ON_LO, the gate's on_square test at the earliest
-- step on). Returns true, or false and why.
function M.rebuild_fits(state, world, info, S, I, now)
  if not firing(S, I, now) then return true end
  local missing = {}
  for _, w in ipairs(S.walls) do
    local tt = U.ttype(w.mx, w.my)
    if tt ~= C.T_BUILDING and tt ~= C.T_HALFBUILD then missing[#missing + 1] = w end
  end
  if #missing == 0 then return true end
  local min_iv = M.repair_min_iv(info)
  if I < min_iv then return false, string.format("iv=%d<%d lag=%d", I, min_iv, M.lag_gt(info)) end
  local tx, ty = info.tankx / 256, info.tanky / 256
  local best
  for _, w in ipairs(missing) do
    if U.ttype(w.mx, w.my) == C.T_FOREST then return true end
    local sc = M.square_class(world, w.mx, w.my)
    if sc == "can" or sc == "river" then
      local walk = M.walk_gt(tx, ty, w.mx, w.my)
      if walk + C.BSV2_ONSQUARE_GT <= I - C.BSV2_STEP_ON_LO then return true end
      if not best or walk < best.walk then best = { walk = walk, w = w } end
    end
  end
  if not best then return false, "no_buildable_square" end
  return false, string.format("walk=%d+%d>%d-%d wall=(%d,%d)", best.walk, C.BSV2_ONSQUARE_GT,
    I, C.BSV2_STEP_ON_LO, best.w.mx, best.w.my)
end

function M.verdict(state, world, info, S, barm, now, x)
  local tx, ty = info.tankx, info.tanky
  -- an enemy tank near with a clear shot
  local near = (C.TANK_COMBAT_ENGAGE_RANGE or 7) * 256
  for _, e in ipairs(state.perc and state.perc.enemy_tanks or {}) do
    if e.wx and e.wy then
      local dx, dy = e.wx - tx, e.wy - ty
      if dx * dx + dy * dy <= near * near then
        local clear = true
        local len = sqrt(dx * dx + dy * dy) / 256
        local n = math.max(1, math.ceil(len * 4))
        for s = 1, n - 1 do
          local mx, my = floor((tx + dx * s / n) / 256), floor((ty + dy * s / n) / 256)
          local tt = U.ttype(mx, my)
          if tt == C.T_BUILDING or tt == C.T_HALFBUILD then clear = false; break end
        end
        if clear then return "enemy_tank" end
      end
    end
  end
  local full = x.tank_full_armour or C.TANK_FULL_ARMOUR or 40
  if barm and barm < C.BSV2_BASE_GIVE_MIN and (info.armour or 0) < full then
    return string.format("base_armour=%d<%d", barm, C.BSV2_BASE_GIVE_MIN)
  end
  -- C.BSV2_OTHER_SHELLS: non-pill shells (an ally's line of fire at the
  -- pill, a far enemy) land on the tank where no shield wall stops them.
  -- When they come at least as often as the base gives armour
  -- (BSV2_BASE_GIVE_GT, one give per hit of 5), the pad only loses: leave.
  local oiv = S and M.other_iv(S, "tank", now)
  if oiv and oiv <= C.BSV2_BASE_GIVE_GT then
    return string.format("other_shells iv=%d<=%d", oiv, C.BSV2_BASE_GIVE_GT)
  end
  local pk = S and S.park
  if pk and pk.out then return nil end
  local I = S and M.interval(state, S, x, now) or nil
  local v = S and S.v2
  if S and v and info.man_status == C.LGM_DEAD then
    if not v.dead_at then v.dead_at = now end
    local left = M.shield_left(state, S, info, true)
    if now - v.dead_at < left * I then return nil end
  elseif v then
    v.dead_at = nil
  end
  -- C.BSV2_SHOVE_PARK_REF: the front wall where the tank parks (a hit
  -- shoved it off the covered point; steering drives it back).
  local left, front = M.shield_left(state, S, info, true)
  if front and info.man_status ~= C.LGM_DEAD then
    if not firing(S, I, now) then return nil end
    -- C.BSV2_OTHER_SHELLS: non-pill shells on the wall too: the wall loses
    -- a hit every Iw, the pill's and theirs together.
    local Iw = I
    local owiv = M.other_iv(S, "wall", now)
    if owiv then Iw = floor(1 / (1 / I + 1 / owiv)) end
    if Iw < M.repair_min_iv(info) then
      -- No repair in place at this interval. Stay while the hits left
      -- outlast the rest of the refuel (no entry give: already on the pad);
      -- else leave before the last hit (I < BSV2_LEAVE_IV: at once).
      local rest = M.refuel_need_gt(state, info, x) - C.BSV2_BASE_GIVE_GT
      if left * Iw >= rest then return nil end
      if Iw < C.BSV2_LEAVE_IV then return string.format("iv=%d<%d left=%d rest=%d", Iw, C.BSV2_LEAVE_IV, left, rest) end
      if left <= 1 then return string.format("last_hit iv=%d rest=%d", Iw, rest) end
      return nil
    end
    if (info.trees or 0) < 1 and left <= 1 then return "no_trees_last_hit" end
    return nil
  end
  -- The tank is exposed. A plan still building (S with walls to put up and
  -- a live builder) stays. Else the unshielded rule.
  -- C.BSV2_EXPOSED_REBUILD_FIT: the plan stays only while a rebuild can
  -- pass the send gate at this interval (M.rebuild_fits); else the
  -- unshielded rule decides (it leaves when the pill outshoots the base,
  -- as at iv 42; it stays when the base still gains on a slow pill).
  local nofit
  if S and #S.walls > 0 and info.man_status ~= C.LGM_DEAD then
    if not C.BSV2_EXPOSED_REBUILD_FIT then return nil end
    local ok, why = M.rebuild_fits(state, world, info, S, I, now)
    if ok then
      if v then v.nofit = nil end
      return nil
    end
    nofit = why
    if v and v.nofit ~= why then
      v.nofit = why
      M.log(state, "no_rebuild_fit", string.format("iv=%d why=%s (unshielded rule decides)", I, tostring(why)))
    end
  end
  local r = M.unshielded(state, world, info, S, barm, now, x, I, full)
  if r and nofit then
    -- C.BSV2_REPAIR_AT_ONCE: the builder is out: the tank waits on the pad
    -- for him (he walks back to it, not after a tank driving off).
    if C.BSV2_REPAIR_AT_ONCE and info.man_status ~= C.LGM_INTANK then
      if v and v.wait_man ~= now - 1 then
        M.log(state, "wait_builder", string.format("why=no_rebuild(%s) %s", tostring(nofit), r))
      end
      if v then v.wait_man = now end
      return nil
    end
    r = "no_rebuild(" .. nofit .. ") " .. r
  end
  return r
end

-- The stay/leave rule for an exposed tank (M.verdict): the pills that reach
-- the tank against the base's armour give. I: the shield pill's interval.
function M.unshielded(state, world, info, S, barm, now, x, I, full)
  local tx, ty = info.tankx, info.tanky
  local QR = require("quick_repair")
  local guns = QR.guns_at(world, tx / 256, ty / 256, (x.pill_range or 2048) / 256)
  -- C.BSV2_OTHER_SHELLS: non-pill shells on the tank add to the pills' rate.
  local oiv = S and M.other_iv(S, "tank", now)
  if #guns == 0 and not oiv then return nil end
  local rate = oiv and 1 / oiv or 0
  for _, g in ipairs(guns) do
    local iv
    if S and S.pill and g.p.mx == S.pill.mx and g.p.my == S.pill.my then iv = I end
    if not iv then
      iv = require("pt2_kill_lock").pill_reload(require("pt2_attack").anger_now(g.p, now), x)
    end
    rate = rate + 1 / math.max(1, iv)
  end
  local give = C.BSV2_BASE_GIVE_GT
  if rate * give >= 1 then return string.format("rate=%.3f/gt>=1/%d", rate, give) end
  if barm then
    local hit = x.shell_damage or 5
    local deficit = math.max(0, full - (info.armour or 0))
    local gives = (deficit / M.armour_give(info)) / (1 - rate * give)
    local exp_hits = math.ceil(gives * give * rate)
    if barm < C.BSV2_BASE_GIVE_MIN + hit * exp_hits then
      return string.format("base_armour=%d<%d+%dx%d", barm, C.BSV2_BASE_GIVE_MIN, hit, exp_hits)
    end
  end
  return nil
end

-- ── Start gate (BASE_SHIELD_ANGRY_SKIP) ──
-- Andrew: "be aware of the pill heatedness and not try this trick if it's
-- angry as it'll be impossible to rebuild in time".
-- Pill interval (gt) at tick T, and its source:
--   "measured": the sustain loop's gap of the pill's last two fires;
--   "engine":   pt2_start.engine_reload from the pill's seen hits
--               (world.lua _eng_hits): the engine ladder, halve per hit
--               (pillbox.c:988-993), +1 per pill_cooldown_ticks of calm
--               (pillbox.c:744-751), rolled forward to T;
--   "model":    the anger proxy (world.lua: +PILL_ANGER_BUMP a hit, less
--               1 / PILL_ANGER_DECAY a gt) at T, mapped by
--               pt2_start.pill_interval (hits = ceil(anger / bump); 0, 1, 2
--               hits = 100, 50, 25; 3 or more = the minimum 6).
function M.est_interval(state, p, T, x)
  local S = state._bss
  local v = S and S.v2
  if v and v.iv and S.pill and S.pill.mx == p.mx and S.pill.my == p.my then
    return v.iv, "measured"
  end
  if p._eng_hits then
    return require("pt2_start").engine_reload(p._eng_hits, T, x), "engine"
  end
  local PA = require("pt2_attack")
  return require("pt2_kill_lock").pill_reload(PA.anger_now(p, T), x), "model"
end

-- gt to refuel to target on a pad (bases.c basesRefueling: armour first,
-- then shells, then mines, one give per refuel time): BSV2_BASE_GIVE_GT
-- to enter, BSV2_BASE_GIVE_GT per armour give of 5, BSV2_SHELL_GIVE_GT per
-- shell (bases.h:78-79).
function M.refuel_need_gt(state, info, x)
  local at = state.armour_target or x.tank_full_armour or C.TANK_FULL_ARMOUR
  local st = state.shell_target or x.tank_full_shells or C.TANK_FULL_SHELLS
  local arm = math.max(0, at - (info.armour or 0))
  local sh = math.max(0, st - (info.shells or 0))
  return math.ceil(C.BSV2_BASE_GIVE_GT + math.ceil(arm / M.armour_give(info)) * C.BSV2_BASE_GIVE_GT
                   + math.ceil(sh / M.shells_give(info)) * C.BSV2_SHELL_GIVE_GT)
end

-- Armour and shells one base give hands over (rules.base_armour_give,
-- rules.base_shells_give; bases.h BASE_ARMOUR_GIVE 5, BASE_SHELLS_GIVE 1).
-- A missing rule, or 0, reads as the classic value: a base that gives
-- nothing never fills the tank, and the model has no finite time for it.
local function give_rule(info, k, dflt)
  local r = info and info.rules
  local v = r and r[k]
  if type(v) == "number" and v > 0 then return v end
  return dflt
end
function M.armour_give(info) return give_rule(info, "base_armour_give", 5) end
function M.shells_give(info) return give_rule(info, "base_shells_give", 1) end

-- The start test for one pill at interval I: true when the shield holds
-- for the whole refuel: I >= M.repair_min_iv (repair in place works), or
-- the wall's hits (a new wall: BSV2_WALL_LIFE) x I covers the refuel.
-- info: for the order delay in repair_min_iv (nil: no lag).
function M.sustainable(I, need, life, info)
  if I >= M.repair_min_iv(info) then return true end
  return (life or C.BSV2_WALL_LIFE) * I >= need
end

-- Called for each friendly refuel candidate b (goals.lua). Returns true
-- when the trick is off on this pad: an angry hostile pill in range of the
-- pad will not calm enough by the tank's arrival and the pad has no park
-- point safe without a wall. Then the base is blocked for refuel until the
-- predicted calm time (re-checked when the block runs out), and one
-- BASE_SHIELD_ANGRY_SKIP line is logged.
function M.start_skip(state, world, info, b, tmx, tmy, now)
  local S = state._bss
  if S and S.bmx == b.mx and S.bmy == b.my then return false end   -- in the loop
  local bk = U.mkey(b.mx, b.my)
  if state.blocked and state.blocked[bk] and state.blocked[bk] > now then return false end
  local x = require("live_physics").context(info, {})
  local QR = require("quick_repair")
  local guns = QR.guns_at(world, b.mx + 0.5, b.my + 0.5, (x.pill_range or 2048) / 256)
  if #guns == 0 then return false end
  local need = M.refuel_need_gt(state, info, x)
  local ctx = { x = x, need = need }
  for _, g in ipairs(guns) do
    local p = g.p
    local angry, I, src, Ia, srca, arrive = M.pill_angry_skip(state, world, info, b.mx, b.my, p, tmx, tmy, now, ctx)
    if angry then
      local target = math.min(M.repair_min_iv(info), math.ceil(need / C.BSV2_WALL_LIFE))
      local calm = math.max(0, target - Ia) * (x.pill_cooldown_ticks or 32)
      local until_t = now + arrive + math.max(calm, C.BSV2_ANGRY_RECHECK_GT)
      U.set_blocked(state, U.mkey(b.mx, b.my), until_t, "base_shield_angry_skip")
      print2(string.format(
        "BASE_SHIELD_ANGRY_SKIP t=%d base=(%d,%d) pill=(%d,%d) anger=%.2f iv_now=%d(%s) iv_arrive=%d(%s) arrive=+%d need=%d hits=%d calm_at=%d",
        now, b.mx, b.my, p.mx, p.my, require("pt2_attack").anger_now(p, now), I, src,
        Ia, srca, arrive, need, C.BSV2_WALL_LIFE, until_t))
      return true
    end
  end
  return false
end

-- start_skip's test for one pill p on pad (bmx,bmy), with no side effects.
-- Also used by goals.lua M.refuel_shield_price (C.REFUEL_SHIELDED_PRICE),
-- so the refuel price takes the same anger verdict as the shield start.
-- true when the pill is too angry for the wall trick: its interval is not
-- sustainable now and not by our arrival (tank travel from (tmx,tmy)),
-- and the pad has no park point that needs no wall. ctx (optional,
-- shared across pills of one pad): x = live_physics context, need =
-- refuel_need_gt, arrive (filled on first use). Returns angry, I, src, Ia,
-- srca, arrive (Ia, srca, arrive nil when the pill is calm now).
function M.pill_angry_skip(state, world, info, bmx, bmy, p, tmx, tmy, now, ctx)
  ctx = ctx or {}
  local x = ctx.x
  if not x then x = require("live_physics").context(info, {}); ctx.x = x end
  local need = ctx.need
  if not need then need = M.refuel_need_gt(state, info, x); ctx.need = need end
  local I, src = M.est_interval(state, p, now, x)
  if M.sustainable(I, need, nil, info) then return false, I, src end
  local arrive = ctx.arrive
  if not arrive then
    arrive = 0
    if tmx and not (tmx == bmx and tmy == bmy) then
      local t = cpf.estimate_tank_travel_ticks(tmx, tmy, bmx, bmy, info.inboat and 1 or 0)
      if t and t > 0 then arrive = t end
    end
    ctx.arrive = arrive
  end
  local Ia, srca = M.est_interval(state, p, now + arrive, x)
  if M.sustainable(Ia, need, nil, info) then return false, I, src, Ia, srca, arrive end
  -- a park point with no wall (out of range or missed) needs no trick
  local _, pk = M.plan(state, world, p, bmx, bmy, nil)
  if pk and pk.out then return false, I, src, Ia, srca, arrive end
  return true, I, src, Ia, srca, arrive
end

-- Leave: block this base for refuel for BSV2_LEAVE_HOLD_GT (util.set_blocked,
-- the same block goals.lua's refuel candidates skip), log once.
-- C.BSV2_LEAVE_DROP_GOAL: every leave verdict also marks the pad for
-- M.leave_drops_goal (init.lua's goal check on the next think).
function M.leave(state, bmx, bmy, why, now, S, info, x)
  if C.BSV2_LEAVE_DROP_GOAL then
    state._bsv2_leave = { mx = bmx, my = bmy, t = now, why = why }
  end
  if C.PAD_EXIT_AWAY and S and S.pill and info and info.tankx then
    M.exit_mark(state, info, S, bmx, bmy, now, x)
  end
  local key = U.mkey(bmx, bmy)
  local until_t = now + C.BSV2_LEAVE_HOLD_GT
  if state.blocked and state.blocked[key] and state.blocked[key] > now then return end
  U.set_blocked(state, key, until_t, "base_shield_v2_leave")
  print2(string.format("BASE_SHIELD_V2_LEAVE t=%d pad=(%d,%d) why=%s until=%d",
    now, bmx, bmy, why, until_t))
end

-- C.BSV2_LEAVE_DROP_GOAL (2026-12-11; ex9 iv42 off t=521..554, lag200 on
-- t=1181..1255): asked by init.lua's committed-goal check each think.
-- Returns the leave mark ({ mx, my, t, why }) when the committed goal is a
-- refuel at the pad the base shield loop left (M.leave) and the leave's
-- refuel block on it still runs: the goal is dropped now, not when a later
-- refuel pass marks the base blocked (refuel_hold stops the timer replan,
-- so that pass came 33..74 thinks late while the tank sat on the pad).
-- Else nil. The mark is used once. Knob off: nil.
function M.leave_drops_goal(state, goal, now)
  local lv = state._bsv2_leave
  if not lv then return nil end
  state._bsv2_leave = nil
  if not (C.BSV2_LEAVE_DROP_GOAL and goal and goal.kind == "refuel_at_base") then return nil end
  if goal.mx ~= lv.mx or goal.my ~= lv.my then return nil end
  local key = U.mkey(lv.mx, lv.my)
  if not (state.blocked and (state.blocked[key] or 0) > now) then return nil end
  return lv
end

-- ── C.PAD_LEAVE_SURVIVE_TURN (2026-12-11, Andrew: option A, "leave only if
-- the tank can survive the turn") ──
-- The hits that land on the tank between a pad leave now and the tank out
-- of the shield pill's range. dest: the square the tank drives to (the
-- angry-pill move's safer base), nil = straight away from the pill (the
-- base shield leave: the next goal is not known yet). Inputs:
--   turn_gt:  the heading error to the exit bearing, turned at the engine
--             rate (steering.turn_rate_brads on the tank's square, brads
--             per think) with the engine's ramp (lgm_aim TURN_RAMP_CALLS
--             calls at 1 / TURN_RAMP_DIV of the rate, 2 calls a think);
--   drive_gt: the straight line along the exit bearing to the first point
--             past the pill's range (M.range_wu), cpf.estimate_tank_travel_
--             ticks to that square; blocked: that distance at x.speed_road;
--   fires:    the pill's fires in (now, now + turn_gt + drive_gt], one per
--             M.interval from its last fire S.v2.f1 (no fire seen: one now);
--   absorbed: the fires of the turn (the tank still on the pad) that land
--             on the front wall, up to its hits left (M.shield_left);
--   hits = fires - absorbed, x.hit_taken armour each.
-- Turning and driving are added (the engine turns while it drives, but the
-- tank also starts from 0 speed: the estimator has no acceleration).
function M.exit_estimate(state, info, S, now, x, dest)
  local tx, ty = info.tankx, info.tanky
  local pcx, pcy = S.pill.mx * 256 + 128, S.pill.my * 256 + 128
  local hx, hy
  if dest then
    hx, hy = dest.mx * 256 + 128 - tx, dest.my * 256 + 128 - ty
  else
    hx, hy = tx - pcx, ty - pcy
  end
  local len = sqrt(hx * hx + hy * hy)
  if len < 1 then hx, hy, len = 0, -1, 1 end
  hx, hy = hx / len, hy / len
  local want = math.atan2(hx, -hy) * 256 / C.TWO_PI   -- U.aim_at_f, without the init.lua atan shim
  local d = abs(((info.tank_angle or info.direction or 0) - want) % 256)
  if d > 128 then d = 256 - d end
  -- turn
  local tmx, tmy = floor(tx / 256), floor(ty / 256)
  local rate = require("steering").turn_rate_brads(info, U.ttype(tmx, tmy))
  local LA = require("lgm_aim")
  local calls, div = LA.TURN_RAMP_CALLS, LA.TURN_RAMP_DIV
  local slow = rate / 2 / div                 -- brads per call in the ramp
  local turn_gt = 0
  if rate > 0 and d > 0 then
    if d <= calls * slow then
      turn_gt = math.ceil(d / slow / 2)
    else
      turn_gt = calls / 2 + math.ceil((d - calls * slow) / rate)
    end
  end
  -- drive out of range along the exit bearing
  local R = M.range_wu()
  local rx, ry = tx - pcx, ty - pcy
  local b = rx * hx + ry * hy
  local c = rx * rx + ry * ry - R * R
  local dout = 0
  if c <= 0 then dout = -b + sqrt(b * b - c) end
  if dest and dout > len then dout = len end
  local drive_gt = 0
  if dout > 0 then
    local emx, emy = floor((tx + hx * dout) / 256), floor((ty + hy * dout) / 256)
    local t = cpf.estimate_tank_travel_ticks(tmx, tmy, emx, emy, info.inboat and 1 or 0)
    if type(t) == "number" and t >= 0 then
      drive_gt = t
    else
      drive_gt = math.ceil(dout / math.max(1, (x and x.speed_road) or 16))
    end
  end
  local exit_gt = turn_gt + drive_gt
  -- the pill's fires in the exit
  local I = math.max(1, (M.interval(state, S, x, now)))
  local f1 = S.v2 and S.v2.f1
  local nextf = now
  if f1 then
    nextf = f1 + I * (floor((now - f1) / I) + 1)
    if f1 > now then nextf = f1 end
  end
  local function fires_by(t)
    if nextf > t then return 0 end
    return 1 + floor((t - nextf) / I)
  end
  local fires = fires_by(now + exit_gt)
  local left, front = M.shield_left(state, S, info)
  local absorbed = front and math.min(left, fires_by(now + turn_gt)) or 0
  local hits = math.max(0, fires - absorbed)
  return {
    hits = hits, dmg = (x and x.hit_taken) or (x and x.shell_damage) or 5,
    exit_gt = exit_gt, turn_gt = turn_gt, drive_gt = drive_gt, turn_brads = d,
    dout = dout, iv = I, fires = fires, absorbed = absorbed, left = left, front = front,
  }
end

-- true when the pad leave must wait (C.PAD_LEAVE_SURVIVE_TURN): the exit
-- hits (M.exit_estimate) take more than the tank's armour (the engine kills
-- a tank when a hit's damage is over its armour, tank.c tankApplyDamage),
-- and staying still gains armour: the front wall stands (hits left) and the
-- base can give (base armour BSV2_BASE_GIVE_MIN or more, or unknown), the
-- tank under full armour (C.BSV2_OTHER_SHELLS: and no non-pill shells on
-- the tank as often as the base gives). Staying with no gain only loses
-- more, so then the leave goes. That is also the least-bad end of
-- C.BSV2_EXPOSED_REBUILD_FIT: an exposed tank (no front wall) never holds.
-- site: "bsv2" (the leave verdict, why = its reason) or "angry_move"
-- (dest = the safer base). barm: M.base_armour(info).
-- Logs PAD_LEAVE_HOLD / PAD_LEAVE_GO on change. Knob off: false.
function M.leave_hold(state, info, S, barm, now, x, site, why, dest)
  if not (C.PAD_LEAVE_SURVIVE_TURN and S and S.pill and info.tankx) then return false end
  local e = M.exit_estimate(state, info, S, now, x, dest)
  local arm = info.armour or 0
  local need = e.hits * e.dmg
  local full = (x and x.tank_full_armour) or C.TANK_FULL_ARMOUR or 40
  local survive = need <= arm
  local gain = e.front ~= nil and e.left >= 1 and arm < full
               and (barm == nil or barm >= C.BSV2_BASE_GIVE_MIN)
  -- C.BSV2_OTHER_SHELLS: non-pill shells on the tank at least as often as
  -- the base gives: staying loses armour too, so the leave goes.
  local oiv = M.other_iv(S, "tank", now)
  if oiv and oiv <= C.BSV2_BASE_GIVE_GT then gain = false end
  local hold = (not survive) and gain
  local go_why = survive and "survive" or "no_gain"
  local key = string.format("%s|%s|%d|%d", site, tostring(hold), e.hits, arm)
  local L = state._pad_leave_log
  if not L then L = {}; state._pad_leave_log = L end
  if L[site] ~= key then
    L[site] = key
    local mx, my = floor(info.tankx / 256), floor(info.tanky / 256)
    print2(string.format(
      "%s t=%d site=%s why=%s pad=(%d,%d) pill=(%d,%d) arm=%d hits_need=%d dmg=%d need=%d exit_gt=%d turn=%d(%db) drive=%d out=%.0fwu iv=%d fires=%d wall_abs=%d wall_left=%d base=%s%s%s",
      hold and "PAD_LEAVE_HOLD" or "PAD_LEAVE_GO", now, site, tostring(why), mx, my,
      S.pill.mx, S.pill.my, arm, e.hits, e.dmg, need, e.exit_gt, e.turn_gt, floor(e.turn_brads + 0.5),
      e.drive_gt, e.dout, e.iv, e.fires, e.absorbed, e.left, tostring(barm),
      dest and string.format(" dest=(%d,%d)", dest.mx, dest.my) or "",
      hold and "" or (" go=" .. go_why)))
  end
  return hold
end

-- Forget the log key of a site (its leave reason went away), so the next
-- leave logs its first verdict again.
function M.leave_hold_reset(state, site)
  local L = state._pad_leave_log
  if L then L[site] = nil end
end

-- ── C.PAD_EXIT_AWAY (2026-12-11, arena ex14_iv42_on) ──
-- After BASE_SHIELD_SUSTAIN leave at t=605 the tank sat on the pad facing
-- the wall square west of it, with the pill one square south-west. The
-- next goal's route went east, a half turn. steer_core turned the short way
-- (left, through south, which sweeps the nose across the pill) and drove
-- forward while it turned (the target was 8 squares off, so no turn speed
-- cap). The first move went west into the rubble square (101,131), toward
-- the pill, and the tank died at (106,131) t=764.
-- The exit phase: from the leave (M.leave) until the tank is out of the
-- pill's range (M.in_range), or the exit time of M.exit_estimate has gone
-- by (now + exit_gt at the leave), or the goal is the pill itself. While it
-- runs, each think (steering.lua M.steer, after steer_core):
--   * facing toward the pill (the heading within a quarter turn of the
--     pill's bearing, so a move forward is a step toward it): no throttle
--     (brake while rolling), and turn to the heading we want by the side
--     whose sweep does not cross the pill's bearing;
--   * the route's next square (state._steer_lx/ly, else the goal square)
--     lies toward the pill: drive straight away from it (the exit bearing
--     of M.exit_estimate) instead;
--   * else the route's own keys, but a turn the long way round (the
--     u-turn latch, state._uturn) is turned the short way, which never
--     sweeps toward the pill from here.
-- Only what a player sees: the pill's square and our tank. No new numbers.
function M.exit_mark(state, info, S, bmx, bmy, now, x)
  local X = state._pad_exit
  if X and X.bmx == bmx and X.bmy == bmy and X.pmx == S.pill.mx and X.pmy == S.pill.my then
    return
  end
  local e = M.exit_estimate(state, info, S, now, x, nil)
  state._pad_exit = { pmx = S.pill.mx, pmy = S.pill.my, bmx = bmx, bmy = bmy,
                      t = now, until_t = now + e.exit_gt, mode = nil }
  print2(string.format("PAD_EXIT_START t=%d pad=(%d,%d) pill=(%d,%d) exit_gt=%d until=%d dir=%d",
    now, bmx, bmy, S.pill.mx, S.pill.my, e.exit_gt, now + e.exit_gt,
    floor((info.tank_angle or info.direction or 0) + 0.5)))
end

-- Bearing (brads, 0 north, 64 east: U.aim_at_f) from (ax,ay) to (bx,by), world units.
local function bearing(ax, ay, bx, by)
  return (math.atan2(bx - ax, -(by - ay)) * 256 / C.TWO_PI) % 256
end
-- True when heading h has a part toward bearing tow (within a quarter turn).
local function toward(h, tow)
  return abs(U.adiff(h, tow)) < 64
end

function M.exit_steer(state, info, goal, keys, taps)
  local X = state._pad_exit
  if not X then return keys, taps end
  local now = state.tick or 0
  local tx, ty = info.tankx, info.tanky
  local endwhy
  if info.dead or not tx then endwhy = "dead"
  elseif info.inboat then endwhy = "boat"
  elseif now > X.until_t then endwhy = "time"
  elseif not M.in_range(X.pmx, X.pmy, tx, ty) then endwhy = "out_of_range"
  elseif goal and goal.mx == X.pmx and goal.my == X.pmy then endwhy = "goal_on_pill"
  end
  if endwhy then
    state._pad_exit = nil
    print2(string.format("PAD_EXIT_END t=%d pad=(%d,%d) pill=(%d,%d) why=%s since=%d tank=(%.2f,%.2f)",
      now, X.bmx, X.bmy, X.pmx, X.pmy, endwhy, now - X.t, (tx or 0) / 256, (ty or 0) / 256))
    return keys, taps
  end
  if not keys then return keys, taps end
  local pcx, pcy = X.pmx * 256 + 128, X.pmy * 256 + 128
  local tow = bearing(tx, ty, pcx, pcy)
  local away = (tow + 128) % 256
  local f = info.tank_angle or info.direction or 0
  local nx, ny = state._steer_lx, state._steer_ly
  if not nx and goal and goal.mx then nx, ny = goal.mx, goal.my end
  local want = nx and bearing(tx, ty, nx * 256 + 128, ny * 256 + 128) or away
  local route_toward = toward(want, tow)
  if route_toward then want = away end
  local facing_toward = toward(f, tow)
  local fi, wi = floor(f + 0.5) % 256, floor(want + 0.5) % 256
  local corr = U.adiff(fi, wi)
  local TURN = bit.bor(KEY_TURNLEFT, KEY_TURNRIGHT)
  local mode
  if facing_toward or route_toward then
    -- The short way, unless it sweeps across the pill's bearing.
    local side = corr >= 0 and 1 or -1
    local cp = U.adiff(fi, floor(tow + 0.5) % 256)
    if corr ~= 0 and (cp >= 0) == (corr >= 0) and abs(cp) < abs(corr) then side = -side end
    keys = bit.band(keys, bit.bnot(bit.bor(TURN, KEY_FASTER, KEY_SLOWER)))
    if taps then taps = bit.band(taps, bit.bnot(TURN)) end
    if corr ~= 0 then keys = bit.bor(keys, side > 0 and KEY_TURNRIGHT or KEY_TURNLEFT) end
    if facing_toward then
      if (info.speed or 0) > 0 then keys = bit.bor(keys, KEY_SLOWER) end
      mode = side > 0 and "pivot_right" or "pivot_left"
    else
      keys = bit.bor(keys, KEY_FASTER)
      mode = "straight_away"
    end
    state._uturn = nil
  else
    mode = "route"
    -- The route's keys; a turn the long way round goes the short way.
    local kr = bit.band(keys, KEY_TURNRIGHT) ~= 0
    local kl = bit.band(keys, KEY_TURNLEFT) ~= 0
    if corr ~= 0 and ((kr and corr < 0) or (kl and corr > 0)) then
      keys = bit.band(keys, bit.bnot(TURN))
      keys = bit.bor(keys, corr > 0 and KEY_TURNRIGHT or KEY_TURNLEFT)
      state._uturn = nil
      mode = "route_short_turn"
    end
  end
  if X.mode ~= mode then
    X.mode = mode
    print2(string.format("PAD_EXIT_STEER t=%d mode=%s tank=(%.2f,%.2f) dir=%d want=%d pill_bearing=%d spd=%d",
      now, mode, tx / 256, ty / 256, fi, wi, floor(tow + 0.5) % 256, info.speed or 0))
  end
  return keys, taps
end

-- Do not fire at the shield pill while the loop runs: the shell would land
-- on our own wall. Clears KEY_SHOOT (keys and taps) when the gun points
-- within BSV2_HOLD_FIRE_BRADS of the pill.
function M.hold_fire(state, info, keys, taps)
  local S = state._bss
  if not (S and S.pill and info.tankx) then return keys, taps end
  local ks = rawget(_G, "KEY_SHOOT")
  if not ks then return keys, taps end
  local shoot = (keys and bit.band(keys, ks) ~= 0) or (taps and bit.band(taps, ks) ~= 0)
  if not shoot then return keys, taps end
  local a = U.aim_at(info.tankx, info.tanky, S.pill.mx * 256 + 128, S.pill.my * 256 + 128)
  local d = abs((info.tank_angle or info.direction or 0) - a) % 256
  if d > 128 then d = 256 - d end
  if d <= C.BSV2_HOLD_FIRE_BRADS then
    if keys then keys = bit.band(keys, bit.bnot(ks)) end
    if taps then taps = bit.band(taps, bit.bnot(ks)) end
    if S._hold_fire_t ~= (state.tick or 0) - 1 then
      print2(string.format("BASE_SHIELD_V2_HOLD_FIRE t=%d pill=(%d,%d)", state.tick or 0, S.pill.mx, S.pill.my))
    end
    S._hold_fire_t = state.tick or 0
  end
  return keys, taps
end

-- One BASE_SHIELD_V2_SKIP line per pad and pill (keyed, item 8): no park
-- point with its neighbours covered by one wall; the old rules decide.
function M.skip_log(state, bmx, bmy, pt)
  local key = ((pt.pill.my * 256 + pt.pill.mx) * 256 + bmy) * 256 + bmx
  local sk = state._bsv2_skip
  if not sk then sk = { n = 0, map = {} }; state._bsv2_skip = sk end
  if sk.map[key] then return end
  if sk.n >= (C.BSV2_RAY_CACHE_KEYS or 8) then sk.map, sk.n = {}, 0 end
  sk.map[key] = true
  sk.n = sk.n + 1
  print2(string.format(
    "BASE_SHIELD_V2_SKIP t=%d pad=(%d,%d) pill=(%d,%d) dist=%s anger=%.2f (no one-wall park plan; old rules)",
    state.tick or 0, bmx, bmy, pt.pill.mx, pt.pill.my, tostring(pt.dist), pt.pill.anger or 0))
end

function M.log(state, what, detail)
  local S = state._bss
  print2(string.format("BASE_SHIELD_V2 t=%d %s pad=(%d,%d) %s", state.tick or 0, what,
    S and S.bmx or -1, S and S.bmy or -1, detail or ""))
end

return M
