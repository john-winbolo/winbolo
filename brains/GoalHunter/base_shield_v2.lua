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
function M.square_class(world, mx, my)
  if not U.in_map(mx, my) then return nil end
  local tt = U.ttype(mx, my)
  if tt == C.T_BUILDING or tt == C.T_HALFBUILD then return "stand" end
  if tt == C.T_RIVER or tt == C.T_DEEPSEA or tt == C.T_BOAT or tt == C.T_SWAMP
     or tt == C.T_PILLBOX then return nil end
  if world.base_at and world.base_at[U.mkey(mx, my)] then return nil end
  if require("pill_cover").pill_on_square(world, mx, my) then return nil end
  if mined(mx, my) then return nil end
  if tt == C.T_FOREST then return "forest" end
  return "can"
end

-- ── Builder walk time (gt) ──
-- Speed per square (bolo_map.h:93-101 MAP_MANSPEED_*, lgm.c:947): road,
-- grass, base, boat 16 wu/gt; forest 8; swamp, crater, rubble 4. On the
-- build square a zero speed (wall, half wall) walks at 16 (lgm.c:948-949,
-- the bless square). Straight line in 1/16-square steps from (fx,fy)
-- (tiles) to the centre of (mx,my).
local SPD = nil
function M.man_speed(tt, dest)
  if not SPD then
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
--   D. Tie-breaks in order: full margin; no new wall (out of range first,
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
  -- the candidate walls: every buildable ring square on any ray
  local cands, seen = {}, {}
  for k = 1, 25 do
    for _, sk in ipairs(rsq[k] or {}) do
      local c = class_of(sk)
      if not seen[sk] and (c == "can" or c == "forest") then
        seen[sk] = true
        local ex = exit_c[sk]
        if ex == nil then
          ex = B.base_shield_exit_ok(world, bmx, bmy, sk % 256, floor(sk / 256))
          exit_c[sk] = ex
        end
        if ex then cands[#cands + 1] = sk end
      end
    end
  end
  for j = 0, 4 do
    for i = 0, 4 do
      local k = j * 5 + i + 1
      local cen = (i - 2) * (i - 2) + (j - 2) * (j - 2)
      if covered(k, nil) then
        local m, nb = margin(i, j, nil)
        local need = stand[k] and 1 or 0
        if not free[k] then need = 1 end
        local t = { m == 8 and 0 or 1, 8 - m, 0, need, 0, 0, 0, cen, k }
        if better(t, bt) then best, bt = { i = i, j = j, w = nil, m = m, nb = nb }, t end
      end
      for _, w in ipairs(cands) do
        if covered(k, w) then
          local m, nb = margin(i, j, w)
          local wk = walk_c[w]
          if not wk then wk = M.walk_gt(tcx, tcy, w % 256, floor(w / 256)); walk_c[w] = wk end
          local t = { m == 8 and 0 or 1, 8 - m, 1, 0, class_of(w) == "forest" and 1 or 0,
                      other_sq[w] and 1 or 0, wk, cen, k }
          if better(t, bt) then best, bt = { i = i, j = j, w = w, m = m, nb = nb }, t end
        end
      end
    end
  end
  if not best then return nil end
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
    pk.walk = walk_c[best.w]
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
  v.t0 = v.t0 or now
  -- A seen tank hit: the armour dropped while the pill fires. The engine's
  -- landing on the tank, seen the tick it happens (the predicted v.land_tank
  -- can be off by the fire-detect lag). The build gate opens on it.
  local arm = info.armour
  if arm and v.arm_prev and arm < v.arm_prev and v.f1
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
      if H[k] == 0 then H[k] = 1 elseif not H[k] then H[k] = -1 end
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
        if n and n >= 1 and U.ttype(k % 256, floor(k / 256)) == C.T_HALFBUILD then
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
function M.needs_repair(state, mx, my, I)
  if U.ttype(mx, my) ~= C.T_HALFBUILD then return false end
  local n = hits_tab(state)[my * 256 + mx]
  return n == nil or n < 0 or n >= M.repair_at_hits(I)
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
    if (kind == "build" or kind == "rebuild") and v and not v.f1 and v.t0 and now - v.t0 < I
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

-- Hits left on the shield in front of the tank now (every standing square
-- on its ray), and the front square key (nil: the tank is exposed).
function M.shield_left(state, S, info)
  if not (S and S.pill) then return 0, nil end
  local k = M.land_square(S.pill.mx, S.pill.my, info.tankx, info.tanky)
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
  local _, k = M.shield_left(state, S, info)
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
  local _, k = M.shield_left(state, S, info)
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
  local pk = S and S.park
  if pk and pk.out then return nil end
  local I = S and M.interval(state, S, x, now) or nil
  local v = S and S.v2
  if S and v and info.man_status == C.LGM_DEAD then
    if not v.dead_at then v.dead_at = now end
    local left = M.shield_left(state, S, info)
    if now - v.dead_at < left * I then return nil end
  elseif v then
    v.dead_at = nil
  end
  local left, front = M.shield_left(state, S, info)
  if front and info.man_status ~= C.LGM_DEAD then
    if not firing(S, I, now) then return nil end
    if I < M.repair_min_iv(info) then
      -- No repair in place at this interval. Stay while the hits left
      -- outlast the rest of the refuel (no entry give: already on the pad);
      -- else leave before the last hit (I < BSV2_LEAVE_IV: at once).
      local rest = M.refuel_need_gt(state, info, x) - C.BSV2_BASE_GIVE_GT
      if left * I >= rest then return nil end
      if I < C.BSV2_LEAVE_IV then return string.format("iv=%d<%d left=%d rest=%d", I, C.BSV2_LEAVE_IV, left, rest) end
      if left <= 1 then return string.format("last_hit iv=%d rest=%d", I, rest) end
      return nil
    end
    if (info.trees or 0) < 1 and left <= 1 then return "no_trees_last_hit" end
    return nil
  end
  -- The tank is exposed. A plan still building (S with walls to put up and
  -- a live builder) stays. Else the unshielded rule.
  if S and #S.walls > 0 and info.man_status ~= C.LGM_DEAD then return nil end
  local QR = require("quick_repair")
  local guns = QR.guns_at(world, tx / 256, ty / 256, (x.pill_range or 2048) / 256)
  if #guns == 0 then return nil end
  local rate = 0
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
    local gives = (deficit / 5) / (1 - rate * give)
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
  return math.ceil(C.BSV2_BASE_GIVE_GT + math.ceil(arm / 5) * C.BSV2_BASE_GIVE_GT
                   + sh * C.BSV2_SHELL_GIVE_GT)
end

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
  local arrive
  for _, g in ipairs(guns) do
    local p = g.p
    local I, src = M.est_interval(state, p, now, x)
    if not M.sustainable(I, need, nil, info) then
      if not arrive then
        arrive = 0
        if tmx and not (tmx == b.mx and tmy == b.my) then
          local t = cpf.estimate_tank_travel_ticks(tmx, tmy, b.mx, b.my, info.inboat and 1 or 0)
          if t and t > 0 then arrive = t end
        end
      end
      local Ia, srca = M.est_interval(state, p, now + arrive, x)
      if not M.sustainable(Ia, need, nil, info) then
        -- a park point with no wall (out of range or missed) needs no trick
        local _, pk = M.plan(state, world, p, b.mx, b.my, nil)
        if not (pk and pk.out) then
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
    end
  end
  return false
end

-- Leave: block this base for refuel for BSV2_LEAVE_HOLD_GT (util.set_blocked,
-- the same block goals.lua's refuel candidates skip), log once.
-- C.BSV2_LEAVE_DROP_GOAL: every leave verdict also marks the pad for
-- M.leave_drops_goal (init.lua's goal check on the next think).
function M.leave(state, bmx, bmy, why, now)
  if C.BSV2_LEAVE_DROP_GOAL then
    state._bsv2_leave = { mx = bmx, my = bmy, t = now, why = why }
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
-- tank under full armour. Staying with no gain only loses more, so then
-- the leave goes. site: "bsv2" (the leave verdict, why = its reason) or
-- "angry_move" (dest = the safer base). barm: M.base_armour(info).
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
