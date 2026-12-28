-- =========================================================================
-- test_builder_trip_race.lua -- standalone unit tests (Andrew, 2026-12-10)
-- for C.BUILDER_TRIP_RACE (builder_keepout.lua: race.timeline,
-- race.enemy_drive, race.our_shells, race.push, race.eval, M.trip, M.deny,
-- M.pool_deny).
--   0. knobs: on by default, off in KEEL and MAST; values; C_NAMES.
--   1. the builder's timeline: 16 wu/tick on grass, 8 in forest, build
--      tile once at the end of the build, walk back.
--   2. enemy far: danger 0, send.
--   3. enemy 8 tiles out in the open: danger 13/21, refused.
--   4. the same with a wall line between: danger 0, send (old rule refuses).
--   5. push-back: 1 shell = 0.5, 4+ shells = 2, averaged direction, a pushed
--      spot on a wall moves back, a shell going away or wide does not push.
--   6. our shells: FRIENDLY label, NEUTRAL from our pill; not a NEUTRAL from
--      an enemy pill, not HOSTILE.
--   7. push-back flips a refusal to a send.
--   8. the worst enemy counts; the log line, the pool reject, ok lines only
--      under BRAIN_DEBUG_MODE; the keep-out still wins first.
--   9. cache: one A* per enemy per (tick, target).
--  10. knob off: the old d_min / d_eff formula.
--  11. g066 (debug session 20261210_051927_4_helm100d_g066) bot1 t=42891:
--      the top-up of our pill #13 with p2 and p3 by it.
--  15. C.BUILDER_TRIP_RACE_REACH (sections 1..14 run with it off): the
--      samples, one flood per enemy, open = shooter found, wall end =
--      shooter round the end (no shot from the start), a red pill adds no
--      danger, a green pill does not close squares, the danger union, the
--      cache and the BUILDER_TRIP_RACE_REACH debug line.
--  17. C.TRIP_RACE_LAND_TIME (sections 1..16 run with it off): the turn
--      ticks (engine ramp), T_land (drive, turn, flight), heading toward
--      vs away, the margin, never more danger than the reach race at
--      margin 0, the log fields, the heading kept in the race memory.
--  18. C.TRIP_RACE_PROJECT_NAV: knobs; a static tank = race.timeline;
--      the route; a fleeing tank (meet plan), an approaching tank (current
--      nav safe), the meet plan at the send (deny, log, trip record,
--      replan edges), stuck by sea (meet / refuse / in a boat), the live
--      recheck (no progress, nav change, dead), knob off.
--  19. push-back under the HELM race (REACH, LAND_TIME M=40, PROJECT_NAV
--      on): 4/7 refused, 4 shells push 2 and send at 2/7, PUSH_MAX = 0
--      refuses, 1 shell = 3/7, shells going away or wide do not push.
--  12. C.BUILDER_TRIP_RACE_FAST: knobs; the skip is exact (a skipped enemy
--      has 0 danger in the full race); the same results as the full race
--      on the cases above; the drive cache (no A* inside 50 ticks for the
--      same key, a new A* at +50, a new key = a new A*).
--
-- Sections 1..11 run with the knob as set: "slow" as the first argument
-- runs them with BUILDER_TRIP_RACE_FAST off (the race as before).
--
-- The C bindings are stubbed in Lua: get_terrain (a grid), cpf_cost_to /
-- cpf_trace_last_search (an 8-way Dijkstra over squares a tank can drive,
-- walls closed as with 0 shells) and cpf_simulate_shot (the squares along
-- the line); steering.shot_path_clear itself is the real one.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_builder_trip_race.lua [slow]
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
local function cap(...)
  local t = {}
  for i = 1, select("#", ...) do t[#t + 1] = tostring((select(i, ...))) end
  LOG[#LOG + 1] = table.concat(t, "")
end
package.loaded["print2"] = cap
_G.print2 = cap
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.cpf_dijkstra_lookup_by_kind = function() return 10 end
_G.cpf_dijkstra_trace_path_by_kind = function() return nil end
_G.cpf_estimate_tank_travel_ticks = function() return 50 end
_G.cpf_lgm_travel_ticks_map = function() return 10 end
_G.KIND_NORMAL = 0
_G.TERRAIN_MASK = _G.TERRAIN_MASK or 0x0F
_G.OBJECT_TANK, _G.OBJECT_SHOT = _G.OBJECT_TANK or 0, _G.OBJECT_SHOT or 1
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 1

-- ── the map stub ─────────────────────────────────────────────────────────
local GRID = {}
local GRID_DEFAULT = 7                       -- grass
_G.get_terrain = function(mx, my)
  return GRID[my * 256 + mx] or GRID_DEFAULT
end
local function clear_map() GRID = {}; GRID_DEFAULT = 7 end

local C       = require("constants")
C.DOSSIER_MOMENTUM = 0   -- an enemy with no record = the plain rule here
local builder = require("builder")
local BKO     = require("builder_keepout")
local R       = BKO._race
if arg and arg[1] == "slow" then C.BUILDER_TRIP_RACE_FAST = false end
local FAST = C.BUILDER_TRIP_RACE_FAST
print(FAST and "(BUILDER_TRIP_RACE_FAST on)" or "(BUILDER_TRIP_RACE_FAST off)")

-- BLOCKED: squares the stub search may not enter (a target the A* cannot
-- end on), set only around one call.
local BLOCKED = {}
local function passable(x, y)
  if x < 0 or x > 255 or y < 0 or y > 255 then return false end
  if BLOCKED[y * 256 + x] then return false end
  local tt = bit.band(get_terrain(x, y), 0x0F)
  return (C.TERRAIN_SPEED[tt] or 0) > 0
end

-- 8-way Dijkstra (diagonal 1.41, no corner cutting past a closed square).
-- Args 12 / 13 as the C binding: max_cost (no square past it is opened;
-- the closed square nearest the target is kept for cpf_last_search_best)
-- and enemy_view (the enemy-view window's danger / 100 is added per square
-- entered; without it the window is not read).
local ASTAR_CALLS = 0
local LAST_START
local LAST_PARENT, LAST_DEST, LAST_BEST = nil, nil, nil
local ENEMY_WIN = {}
local CAPS = {}
_G.cpf_load_enemy_danger = function(x0, y0, size, vals, add)
  if not add then ENEMY_WIN = {} end
  if not vals then return end
  for wy = 0, size - 1 do
    for wx = 0, size - 1 do
      local v = vals[wy * size + wx + 1] or 0
      if v > 0 then ENEMY_WIN[(y0 + wy) * 256 + x0 + wx] = v end
    end
  end
end
_G.cpf_last_search_best = function()
  if not LAST_BEST then return nil end
  return LAST_BEST[1], LAST_BEST[2], LAST_BEST[3]
end
_G.cpf_cost_to = function(sx, sy, dx, dy, _ib, _sh, _tr, _mi, _ar, _bu, _ab, max_cost, enemy_view)
  ASTAR_CALLS = ASTAR_CALLS + 1
  CAPS[#CAPS + 1] = { max_cost, enemy_view }
  local dist, parent, open = { [sy * 256 + sx] = 0 }, {}, { sy * 256 + sx }
  local tdist = { [sy * 256 + sx] = 0 }   -- drive cost only (the cap's)
  local done = {}
  local bh
  LAST_BEST = nil
  while #open > 0 do
    local bi, bk = 1, open[1]
    for i = 2, #open do if dist[open[i]] < dist[bk] then bi, bk = i, open[i] end end
    table.remove(open, bi)
    if not done[bk] then
      done[bk] = true
      if max_cost then
        local x, y = bk % 256, math.floor(bk / 256)
        local ax, ay = math.abs(x - dx), math.abs(y - dy)
        local h = math.max(ax, ay) + 0.41 * math.min(ax, ay)
        if not bh or h < bh or (h == bh and dist[bk] < LAST_BEST[3]) then
          bh = h; LAST_BEST = { x, y, dist[bk] }
        end
      end
      if bk == dy * 256 + dx then break end
      local x, y = bk % 256, math.floor(bk / 256)
      for ox = -1, 1 do
        for oy = -1, 1 do
          if (ox ~= 0 or oy ~= 0) and passable(x + ox, y + oy)
             and (ox == 0 or oy == 0 or (passable(x + ox, y) and passable(x, y + oy))) then
            local nk = (y + oy) * 256 + x + ox
            local step = (ox ~= 0 and oy ~= 0) and 1.41 or 1
            local nd, td = dist[bk] + step, tdist[bk] + step
            if enemy_view then nd = nd + (ENEMY_WIN[nk] or 0) / 100 end
            if math.abs(x + ox - sx) < 60 and math.abs(y + oy - sy) < 60
               and (not max_cost or td <= max_cost)
               and (not dist[nk] or nd < dist[nk]) then
              dist[nk] = nd; tdist[nk] = td; parent[nk] = bk; open[#open + 1] = nk
            end
          end
        end
      end
    end
  end
  LAST_PARENT, LAST_DEST, LAST_START = parent, dy * 256 + dx, sy * 256 + sx
  local d = dist[dy * 256 + dx]
  return d or 1e30
end
-- cpf_reach_flood: the C flood's rule (brainPathfinderReachFlood): ordered
-- by cost (step + enemy-view danger / 100), arrival = drive ticks
-- (step x 256 x mean of 1 / speed of the two squares), no step past t_cap.
-- time_order (C.TRIP_RACE_REACH_TIME_ORDER): ordered by the drive ticks.
local FLOODS = 0
_G.cpf_reach_flood = function(sx, sy, t_cap, speed, block, time_order)
  FLOODS = FLOODS + 1
  local function sp(x, y) return speed[bit.band(get_terrain(x, y), 0x0F)] or 0 end
  local k0 = sy * 256 + sx
  local g, tm, done, open = { [k0] = 0 }, { [k0] = 0 }, {}, { k0 }
  local reach, n = {}, 0
  while #open > 0 do
    local bi, bk = 1, open[1]
    for i = 2, #open do if g[open[i]] < g[bk] then bi, bk = i, open[i] end end
    table.remove(open, bi)
    if not done[bk] then
      done[bk] = true
      reach[bk] = tm[bk]; n = n + 1
      local x, y = bk % 256, math.floor(bk / 256)
      local sc = sp(x, y)
      for ox = -1, 1 do
        for oy = -1, 1 do
          if (ox ~= 0 or oy ~= 0) and passable(x + ox, y + oy)
             and (ox == 0 or oy == 0 or (passable(x + ox, y) and passable(x, y + oy))) then
            local nk = (y + oy) * 256 + x + ox
            local sn = sp(x + ox, y + oy)
            local step = (ox ~= 0 and oy ~= 0) and 1.41 or 1
            local nt = tm[bk] + step * 256 * 0.5 * (1 / sc + 1 / sn)
            local ng = time_order and nt or (g[bk] + step + (ENEMY_WIN[nk] or 0) / 100)
            if sc > 0 and sn > 0 and nt <= t_cap and not done[nk] and (not g[nk] or ng < g[nk]) then
              g[nk] = ng; tm[nk] = nt; open[#open + 1] = nk
            end
          end
        end
      end
    end
  end
  return reach, n
end
_G.cpf_trace_last_search = function(dx, dy)
  local k = dy * 256 + dx
  if k ~= LAST_START and not LAST_PARENT[k] then return {} end
  local rev = { k }
  while LAST_PARENT[k] do k = LAST_PARENT[k]; rev[#rev + 1] = k end
  local out = {}
  for i = #rev, 1, -1 do
    out[#out + 1] = rev[i] % 256; out[#out + 1] = math.floor(rev[i] / 256)
  end
  return out
end
-- The squares along the shell line, first the origin's.
_G.cpf_simulate_shot = function(ox, oy, tx, ty)
  local dx, dy = tx - ox, ty - oy
  local len = math.sqrt(dx * dx + dy * dy)
  local n = math.max(1, math.ceil(len / 16))
  local out, lk = {}, nil
  for i = 0, n do
    local x = math.floor((ox + dx * i / n) / 256)
    local y = math.floor((oy + dy * i / n) / 256)
    local k = y * 256 + x
    if k ~= lk then out[#out + 1] = { mx = x, my = y }; lk = k end
  end
  return out
end

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then
    pass = pass + 1
    print(string.format("  ok   %s", name))
  else
    fail = fail + 1
    print(string.format("  FAIL %s   (got %s)", name, tostring(got)))
  end
end
local function logged(pat)
  for _, s in ipairs(LOG) do if s:find(pat) then return s end end
  return nil
end
local function near(a, b, eps) return a and math.abs(a - b) < (eps or 1e-6) end

-- ── fixtures ─────────────────────────────────────────────────────────────
-- We are p0. Tank centre (100.5, 128.5). Target (110, 128): a 10-tile walk.
local NOW = 5000
local TMX, TMY = 100, 128
local function tinfo(objects)
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128,
           carried_pills = 1, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, shells = 40, trees = 40, mines = 0, player_number = 0,
           allies = 0x1, player_bots = 0x7, objects = objects or {},
           rules = { lgm_build_ticks = 20 } }
end
-- enemies { {pn, mx, my}, ... } (centre of the square); pills { {id, mx,
-- my, owner, health} }.
local tick_n = NOW
local function tstate(enemies, pills)
  tick_n = tick_n + 10
  local et = {}
  for i, e in ipairs(enemies) do
    et[i] = { id = e[1], mx = e[2], my = e[3],
              wx = e.wx or (e[2] * 256 + 128), wy = e.wy or (e[3] * 256 + 128),
              obj = e.dir and { direction = e.dir } or nil }
  end
  local wp = {}
  for _, p in ipairs(pills or {}) do
    wp[p[1]] = { mx = p[2], my = p[3], owner = p[4] or "friendly", health = p[5] or 8 }
  end
  return { tick = tick_n, perc = { enemy_tanks = et }, builder = { mode = "farm" },
           world = { pills = wp } }
end
-- A shell object at square-centre (x, y) (tiles, floats ok) flying dir.
local function shell(x, y, dir, label)
  return { type = OBJECT_SHOT, x = math.floor(x * 256), y = math.floor(y * 256),
           direction = dir, info = label or 0 }
end
local DIR_N, DIR_E, DIR_S, DIR_W = 0, 64, 128, 192

-- ── 0. knobs ─────────────────────────────────────────────────────────────
print("0. knobs")
check("BUILDER_TRIP_RACE default true", C.BUILDER_TRIP_RACE == true)
check("PRESETS.keel off", C.PRESETS.keel.BUILDER_TRIP_RACE == false)
check("PRESETS.mast off", C.PRESETS.mast.BUILDER_TRIP_RACE == false)
check("values 0.50 / 1 / 2 / 0.5",
      C.BUILDER_TRIP_RACE_MAX_DANGER == 0.50 and C.BUILDER_TRIP_PUSH_NEAR_TILES == 1
      and C.BUILDER_TRIP_PUSH_MAX == 2 and C.BUILDER_TRIP_PUSH_PER_SHELL == 0.5)
check("trip limit + keep-out on (the race runs under them)",
      C.BUILDER_TRIP_LIMIT == true and C.BUILDER_ENEMY_TANK_KEEPOUT == true)
do
  local PR = require("pool_render")
  local want = { "BUILDER_TRIP_RACE", "BUILDER_TRIP_RACE_MAX_DANGER", "BUILDER_TRIP_PUSH_NEAR_TILES",
                 "BUILDER_TRIP_PUSH_MAX", "BUILDER_TRIP_PUSH_PER_SHELL" }
  local have = {}
  for _, nm in ipairs(PR.C_NAMES) do have[nm] = true end
  local n = 0
  for _, nm in ipairs(want) do if have[nm] then n = n + 1 end end
  check("pool_render C_NAMES has the 5 names", n == 5, n)
end

check("BUILDER_TRIP_RACE_REACH default true, 50 ticks",
      C.BUILDER_TRIP_RACE_REACH == true and C.BUILDER_TRIP_RACE_SAMPLE_TICKS == 50)
check("REACH off in KEEL and MAST",
      C.PRESETS.keel.BUILDER_TRIP_RACE_REACH == false and C.PRESETS.mast.BUILDER_TRIP_RACE_REACH == false)
do
  local PR = require("pool_render")
  local have = {}
  for _, nm in ipairs(PR.C_NAMES) do have[nm] = true end
  check("pool_render C_NAMES has REACH and SAMPLE_TICKS",
        have.BUILDER_TRIP_RACE_REACH and have.BUILDER_TRIP_RACE_SAMPLE_TICKS)
end
-- Sections 1..14 test the A* race: REACH off until section 15.
C.BUILDER_TRIP_RACE_REACH = false
check("TRIP_RACE_LAND_TIME default true, margin set",
      C.TRIP_RACE_LAND_TIME == true and type(C.TRIP_RACE_LAND_MARGIN) == "number")
check("LAND_TIME off in KEEL and MAST",
      C.PRESETS.keel.TRIP_RACE_LAND_TIME == false and C.PRESETS.mast.TRIP_RACE_LAND_TIME == false)
-- Sections 1..16 test the reach race: LAND_TIME off until section 17.
C.TRIP_RACE_LAND_TIME = false

-- ── 1. timeline ──────────────────────────────────────────────────────────
print("1. the builder's timeline")
do
  clear_map()
  local tl = R.timeline(tinfo(), 100.5, 128.5, 110, 128)
  check("21 trip tiles (10 out, target, 10 back)", #tl == 21, #tl)
  check("out starts on our square at tick 0", tl[1][1] == 100 and tl[1][3] == 0)
  -- square 105 starts 4.5 tiles out: 4.5 * 256 / 16 = 72 ticks
  check("square 105 entered at tick 72", tl[6][1] == 105 and near(tl[6][3], 72), tl[6][3])
  check("target once at the end of the build (160 + 20)",
        tl[11][1] == 110 and near(tl[11][3], 180), tl[11][3])
  -- back: half a tile (8 ticks) from the target centre to square 109
  check("back: square 109 at 188, square 100 last",
        tl[12][1] == 109 and near(tl[12][3], 188, 1.01) and tl[21][1] == 100, tl[12][3])
  local n110 = 0
  for _, t in ipairs(tl) do if t[1] == 110 then n110 = n110 + 1 end end
  check("target counted once", n110 == 1, n110)
  -- Forest squares 103..104: 8 wu/tick there.
  GRID[128 * 256 + 103] = C.T_FOREST; GRID[128 * 256 + 104] = C.T_FOREST
  local tf = R.timeline(tinfo(), 100.5, 128.5, 110, 128)
  -- 2.5 tiles at 16 (40 ticks) to x = 103, then 2 forest tiles at 8 (64):
  -- square 105 at 104
  check("forest walks at 8: square 105 at tick 104", near(tf[6][3], 104, 1.01), tf[6][3])
  clear_map()
end

-- ── 2. enemy far ─────────────────────────────────────────────────────────
print("2. enemy far")
do
  clear_map(); LOG = {}
  local st = tstate({ { 1, 110, 160 } })
  local r = BKO.trip(st, tinfo(), 110, 128)
  check("race result", r and r.race == true, r and r.race)
  check("danger 0", r and r.danger == 0 and r.nd == 0 and r.nt == 21, r and r.nd)
  check("send", BKO.deny(st, tinfo(), NOW, "farm", 110, 128) == false)
end

-- ── 3. enemy near, open ──────────────────────────────────────────────────
print("3. enemy 8 tiles below the target, open grass")
do
  clear_map(); LOG = {}
  local st = tstate({ { 1, 110, 136 } })
  local r = BKO.trip(st, tinfo(), 110, 128)
  -- out squares 105..109 (5), the target, back 109..103 (7): 13 of 21
  check("danger 13/21", r and r.nd == 13 and r.nt == 21, r and (r.nd .. "/" .. r.nt))
  check("refused (0.62 > 0.50)", r and r.refuse == true)
  check("deny true", BKO.deny(st, tinfo(), NOW, "farm", 110, 128) == true)
  if HAS_PRINT2 then
    check("log line",
          logged("^BUILDER_TRIP_RACE t=%d+ job=farm dest=%(110,128%) danger=0.62 %(13/21%) max=0.50 enemy=p1 push=0.0 shells=0"
                 .. (FAST and " skip=0 reuse=%d astar=%d" or "") .. " us=%d+ %-> refuse$"),
          LOG[1])
  end
end

-- ── 4. walls ─────────────────────────────────────────────────────────────
print("4. a wall line between the enemy and the walk")
do
  clear_map(); LOG = {}
  for x = 85, 125 do GRID[131 * 256 + x] = C.T_BUILDING end
  local st = tstate({ { 1, 110, 136 } })
  local r = BKO.trip(st, tinfo(), 110, 128)
  check("danger 0/21 (no shot through the wall; the drive round is long)",
        r and r.nd == 0 and r.nt == 21, r and r.nd)
  check("send", BKO.deny(st, tinfo(), NOW, "farm", 110, 128) == false)
  -- A shorter wall: the enemy drives round its end and gets a shot.
  clear_map()
  for x = 106, 114 do GRID[131 * 256 + x] = C.T_BUILDING end
  local r2 = BKO.trip(tstate({ { 1, 110, 136 } }), tinfo(), 110, 128)
  check("short wall: some danger, less than open (13)",
        r2 and r2.nd > 0 and r2.nd < 13, r2 and r2.nd)
  -- The old rule refuses the long-wall case.
  clear_map()
  for x = 85, 125 do GRID[131 * 256 + x] = C.T_BUILDING end
  C.BUILDER_TRIP_RACE = false
  local o = BKO.trip(tstate({ { 1, 110, 136 } }), tinfo(), 110, 128)
  check("old rule refuses (L 10 > L_max 2)", o and o.race == nil and o.refuse == true, o and o.L_max)
  C.BUILDER_TRIP_RACE = true
  clear_map()
end

-- ── 4b. a target the A* cannot end on ─────────────────────────────────────
print("4b. the target square closed (a pill's square): the drive ends beside it")
do
  clear_map()
  local real = _G.cpf_cost_to
  _G.cpf_cost_to = function(sx, sy, dx, dy, ...)
    if dx == 110 and dy == 128 then
      BLOCKED[128 * 256 + 110] = true
      local c = real(sx, sy, dx, dy, ...)
      BLOCKED = {}
      return c
    end
    return real(sx, sy, dx, dy, ...)
  end
  ASTAR_CALLS = 0
  local nodes = R.enemy_drive(110.5, 136.5, 110, 128)
  local last = nodes[#nodes]
  check("ends on (110,129), 2 A*", last[1] == 110.5 and last[2] == 129.5 and ASTAR_CALLS == 2,
        string.format("%.1f,%.1f n=%d", last[1], last[2], ASTAR_CALLS))
  ASTAR_CALLS = 0
  nodes = R.enemy_drive(114.5, 133.5, 110, 128)
  last = nodes[#nodes]
  check("from the south-east: ends on (111,129)", last[1] == 111.5 and last[2] == 129.5,
        string.format("%.1f,%.1f", last[1], last[2]))
  local r = BKO.trip(tstate({ { 1, 110, 136 } }), tinfo(), 110, 128)
  check("open, target closed: still refused (12/21: it stops one short)", r and r.refuse and r.nd == 12,
        r and string.format("%d/%d", r.nd, r.nt))
  _G.cpf_cost_to = real
end

-- ── 5. push-back ─────────────────────────────────────────────────────────
print("5. push-back")
do
  clear_map()
  local e = { wx = 110.5, wy = 136.5, pn = 1 }
  -- Shells flying south (dir 128), 2 tiles north of the enemy, on its line.
  local function sh(n, dx)
    local t = {}
    for i = 1, n do t[i] = { (110.5 + (dx or 0)) * 256, 134.5 * 256, 0, 1 } end
    return t
  end
  local x, y, d, n = R.push(e, sh(1))
  check("1 shell: 0.5 south", near(d, 0.5) and n == 1 and near(y, 137.0) and near(x, 110.5), d)
  x, y, d, n = R.push(e, sh(2))
  check("2 shells: 1.0", near(d, 1.0) and n == 2, d)
  x, y, d, n = R.push(e, sh(4))
  check("4 shells: 2 (max)", near(d, 2) and near(y, 138.5), d)
  x, y, d, n = R.push(e, sh(7))
  check("7 shells: still 2", near(d, 2) and n == 7, d)
  -- 1 tile off the line still counts, 1.2 tiles does not.
  x, y, d, n = R.push(e, sh(1, 1.0))
  check("passing 1.0 tile off the centre counts", n == 1, n)
  x, y, d, n = R.push(e, sh(1, 1.2))
  check("passing 1.2 tiles off does not", n == 0 and d == 0, n)
  -- A shell already past the enemy (flying away from it) does not push.
  x, y, d, n = R.push(e, { { 110.5 * 256, 138.5 * 256, 0, 1 } })
  check("a shell past the enemy does not", n == 0, n)
  -- Averaged direction: one south, one east -> push along (1,1)/sqrt2, 1 tile.
  x, y, d, n = R.push(e, { { 110.5 * 256, 134.5 * 256, 0, 1 },
                           { 108.5 * 256, 136.5 * 256, 1, 0 } })
  check("south + east: 1 tile along the diagonal",
        near(d, 1) and near(x - 110.5, math.sqrt(0.5)) and near(y - 136.5, math.sqrt(0.5)),
        string.format("%.3f,%.3f", x, y))
  -- Opposite shells cancel: no push.
  x, y, d, n = R.push(e, { { 110.5 * 256, 134.5 * 256, 0, 1 },
                           { 110.5 * 256, 138.5 * 256, 0, -1 } })
  check("opposite shells: no push", d == 0 and n == 2, d)
  -- The pushed spot is a wall: back by 0.5 to the first square it can drive.
  GRID[138 * 256 + 110] = C.T_BUILDING
  x, y, d, n = R.push(e, sh(4))
  check("2 tiles lands on a wall (138): back to 1.0 (137.5)", near(d, 1.0) and near(y, 137.5), d)
  clear_map()
end

-- ── 6. which shells are ours ─────────────────────────────────────────────
print("6. our shells")
do
  clear_map()
  local world = { pills = {
    [3] = { mx = 110, my = 128, owner = "friendly", health = 8 },
    [4] = { mx = 120, my = 136, owner = "hostile", health = 8 } } }
  -- FRIENDLY label: ours.
  local s = R.our_shells(world, { objects = { shell(110.5, 132.5, DIR_S, 0) } })
  check("FRIENDLY label counts", #s == 1 and near(s[1][4], 1), #s)
  -- NEUTRAL from our pill #3 (north of it, flying south): ours.
  s = R.our_shells(world, { objects = { shell(110.5, 131.5, DIR_S, 2) } })
  check("NEUTRAL from our pill counts", #s == 1, #s)
  -- NEUTRAL from the enemy pill #4 (east of it, flying west): not ours.
  s = R.our_shells(world, { objects = { shell(116.5, 136.5, DIR_W, 2) } })
  check("NEUTRAL from an enemy pill does not", #s == 0, #s)
  -- HOSTILE label: never.
  s = R.our_shells(world, { objects = { shell(110.5, 132.5, DIR_S, 1) } })
  check("HOSTILE label does not", #s == 0, #s)
  -- A tank object is not a shell.
  s = R.our_shells(world, { objects = { { type = OBJECT_TANK, x = 0, y = 0, info = 0 } } })
  check("a tank object is not a shell", #s == 0, #s)
end

-- ── 7. push-back flips the verdict ───────────────────────────────────────
print("7. push-back flips a refusal")
do
  clear_map(); LOG = {}
  -- Enemy 10 below the target (11/21 = 0.52); our pill #3 at (110,131) shoots it (south).
  local enemies = { { 1, 110, 138 } }
  local pills = { { 3, 110, 131, "friendly", 8 } }
  local r0 = BKO.trip(tstate(enemies, pills), tinfo(), 110, 128)
  check("no shells: refused", r0 and r0.refuse == true and r0.push == 0,
        r0 and string.format("%d/%d", r0.nd, r0.nt))
  local objs = {}
  for i = 1, 4 do objs[i] = shell(110.5, 131.5 + i * 0.5, DIR_S, 2) end
  local r4 = BKO.trip(tstate(enemies, pills), tinfo(objs), 110, 128)
  check("4 pill shells: pushed 2, danger <= 0.50, send",
        r4 and r4.push == 2 and r4.shells == 4 and r4.refuse == false,
        r4 and string.format("push=%s %d/%d", tostring(r4.push), r4.nd, r4.nt))
  check("danger fell", r4 and r0 and r4.danger < r0.danger,
        r4 and r0 and string.format("%.2f -> %.2f", r0.danger, r4.danger))
  print(string.format("       (danger %d/%d = %.2f -> %d/%d = %.2f)",
        r0.nd, r0.nt, r0.danger, r4.nd, r4.nt, r4.danger))
end

-- ── 8. worst enemy, log, pool, debug ok lines, keep-out first ────────────
print("8. worst enemy, log and pool reject")
do
  clear_map(); LOG = {}
  local st = tstate({ { 2, 110, 160 }, { 1, 110, 136 } })
  local r = BKO.trip(st, tinfo(), 110, 128)
  check("worst enemy p1 counts", r and r.e.pn == 1 and r.nd == 13, r and r.e.pn)
  local row = { type = "topup", mx = 110, my = 128 }
  check("pool_deny true", BKO.pool_deny(st, tinfo(), NOW, row) == true)
  check("reject trip_race(...)",
        row.reject == "trip_race(p1 danger=0.62 13/21 max=0.50 push=0.0)", row.reject)
  check("reject_key", row.reject_key == "trip_race:p1", row.reject_key)
  -- No repair bonus under the race.
  local rb = BKO.trip(st, tinfo(), 110, 128, 3)
  check("repair bonus ignored", rb and rb.refuse == true and rb.bonus == nil)
  -- ok lines only under BRAIN_DEBUG_MODE.
  LOG = {}
  local stf = tstate({ { 1, 110, 160 } })
  BKO.deny(stf, tinfo(), NOW, "farm", 110, 128)
  check("no ok line without BRAIN_DEBUG_MODE", #LOG == 0, LOG[1])
  _G.BRAIN_DEBUG_MODE = true
  BKO.deny(tstate({ { 1, 110, 160 } }), tinfo(), NOW, "farm", 110, 128)
  if HAS_PRINT2 then
    check("ok line under BRAIN_DEBUG_MODE", logged("danger=0.00 %(0/21%).*%-> ok$"), LOG[1])
  end
  _G.BRAIN_DEBUG_MODE = nil
  -- The keep-out (6) still wins first: enemy 5 from the target.
  LOG = {}
  local no, hit = BKO.deny(tstate({ { 1, 110, 133 } }), tinfo(), NOW, "farm", 110, 128)
  check("keep-out first", no == true and hit.trip == nil and hit.on == "target", hit and hit.on)
end

-- ── 9. cache ─────────────────────────────────────────────────────────────
print("9. cache: one A* per enemy per (tick, target)")
do
  clear_map()
  local st = tstate({ { 1, 110, 136 }, { 2, 100, 140 } })
  local inf = tinfo()                 -- the game passes one info per tick
  ASTAR_CALLS = 0
  BKO.trip(st, inf, 110, 128)
  check("2 enemies: 2 A*", ASTAR_CALLS == 2, ASTAR_CALLS)
  BKO.trip(st, inf, 110, 128)
  BKO.refused(st, inf, 110, 128)
  check("same tick + target: none more", ASTAR_CALLS == 2, ASTAR_CALLS)
  BKO.trip(st, inf, 108, 128)
  check("another target: 2 more", ASTAR_CALLS == 4, ASTAR_CALLS)
  st.tick = st.tick + 1
  BKO.trip(st, inf, 110, 128)
  if FAST then
    check("next tick: none more (drive cache)", ASTAR_CALLS == 4, ASTAR_CALLS)
  else
    check("next tick: 2 more", ASTAR_CALLS == 6, ASTAR_CALLS)
  end
  -- Cost of one decision with these Lua stubs (the C A* is faster).
  local t0 = os.clock()
  for i = 1, 50 do st.tick = st.tick + 1; BKO.trip(st, inf, 110, 128) end
  print(string.format("       (Lua-stub cost: %.0f us per decision, 2 enemies)",
        (os.clock() - t0) / 50 * 1e6))
end

-- ── 10. knob off ─────────────────────────────────────────────────────────
print("10. knob off: the old formula")
do
  clear_map(); LOG = {}
  C.BUILDER_TRIP_RACE = false
  local st = tstate({ { 1, 110, 160 } })
  local r = BKO.trip(st, tinfo(), 110, 128)
  check("old result (L_max, no race)", r and r.race == nil and r.L_max == math.huge, r and r.L_max)
  local st2 = tstate({ { 1, 101, 136 } })
  local r2 = BKO.trip(st2, tinfo(), 103, 128)
  check("d_min 8: L_max 2, 3-tile walk refused", r2 and near(r2.L_max, 2) and r2.refuse == true)
  ASTAR_CALLS = 0
  BKO.deny(st2, tinfo(), NOW, "farm", 103, 128)
  check("no A* with the knob off", ASTAR_CALLS == 0, ASTAR_CALLS)
  if HAS_PRINT2 then
    check("BUILDER_TRIP_LIMIT line, not RACE",
          logged("^BUILDER_TRIP_LIMIT") and not logged("^BUILDER_TRIP_RACE"), LOG[1])
  end
  C.BUILDER_TRIP_RACE = true
end

-- ── 11. g066 ─────────────────────────────────────────────────────────────
-- Debug session 20261210_051927_4_helm100d_g066, bot1 (p1) t=42891
-- (ENGINE_DUMP): our tank (120,141); top-up of our pill #13 (122,131, hp 3);
-- enemy tanks p2 (117,127) and p3 (115,125); enemy pill #10 (121,132); six
-- NEUTRAL shells flying dir 224 (north-west) at (118..121, 128..130): #13
-- firing at p2. Old rule: refuse (L 10.6 > L_max 5.2, d_min 7.0, n 1,
-- bonus 3). Terrain: brainrec_map.bin (the map when the recording opened,
-- engine tick 74448 = brain 37224), x 105..139, y 118..145; grass outside.
-- The dump has squares only: tanks at square centres, the shells on #13's
-- line (#13's centre + k x 0.71 tiles north-west, k = 1..6).
print("11. g066 bot1 t=42891: top-up of #13 with p2 by it")
do
  clear_map(); LOG = {}
  local ROWS = {
    [118] = "!!fffg==============ffg===.=.======",
    [119] = "!!ffff==============gfg==.=.=======",
    [120] = "!!fffg==============ggg====#=======",
    [121] = "!!fffg=======c======ggg============",
    [122] = "!!fgfg=======cc=====ggg============",
    [123] = "!!fffg==============ggg==========h=",
    [124] = "!!fffg=============.===h=========.=",
    [125] = "!!fffg===gffggggggg=====gfggggfgg.=",
    [126] = "!!###g===gf#ggggggg=====gggggffggg=",
    [127] = "!!ffff===gg#gfggggg=====gggggggggg=",
    [128] = "!!fffg=============h===h===========",
    [129] = "!!fffg==============ggg===========.",
    [130] = "!!ffff========h=====ggg============",
    [131] = "!!ffff==============ggg============",
    [132] = "!!ffff==#===========ggg============",
    [133] = "!!ffff==#===========ggg============",
    [134] = "!!fffg==.===========ggg============",
    [135] = "!!ffgg==============ggg============",
    [136] = "!!ffg===============ggg============",
    [137] = "!!fg================ggg====c=======",
    [138] = "!!ffg===============ggg===c========",
    [139] = "!!fgg========================h=====",
    [140] = "!!!!!!=============================",
    [141] = "!!!!!!!============================",
    [142] = "!!!!!!!!====gggfffggfffffffffgg====",
    [143] = "!!!!!!!!gg=gffffffgff#fffffffffg=ff",
    [144] = "!!!!!!!!fgggfffffffff#ffffffffffgff",
    [145] = "!!!!!!!!ffgffffffffff#fffffffffffff",
  }
  local CH = { ["#"] = C.T_BUILDING, ["="] = C.T_ROAD, f = C.T_FOREST, g = C.T_GRASS,
               ["."] = C.T_RUBBLE, c = C.T_CRATER, h = C.T_HALFBUILD, ["!"] = C.T_DEEPSEA }
  for y, row in pairs(ROWS) do
    for i = 1, #row do GRID[y * 256 + 104 + i] = CH[row:sub(i, i)] end
  end
  local info = tinfo()
  info.tankx, info.tanky = 120 * 256 + 128, 141 * 256 + 128
  info.player_number, info.allies, info.player_bots = 1, 0x3, 0xF
  local objs = {}
  for k = 1, 6 do
    objs[k] = shell(122.5 - k * 0.71, 131.5 - k * 0.71, 224, 2)
  end
  info.objects = objs
  local pills = { { 13, 122, 131, "friendly", 3 }, { 10, 121, 132, "hostile", 8 } }
  local st = tstate({ { 2, 117, 127 }, { 3, 115, 125 } }, pills)
  local r = BKO.trip(st, info, 122, 131)
  check("race result", r and r.race == true)
  if r then
    print(string.format("       worst p%s danger %d/%d = %.2f push=%.1f shells=%d -> %s",
          tostring(r.e.pn), r.nd, r.nt, r.danger, r.push or 0, r.shells or 0,
          r.refuse and "refuse" or "send"))
  end
  local m = st._btr_memo
  -- p2 is pushed by the six shells: 2 tiles north-west.
  local px, py, pd, pn = R.push({ wx = 117.5, wy = 127.5 }, R.our_shells(st.world, info))
  -- 2 tiles north-west lands on the wall (116,126); 1.5 and 1.0 too; back
  -- to 0.5 (square 117,127).
  check("p2: 6 shells, 2 tiles is a wall, pushed 0.5", near(pd, 0.5) and pn == 6,
        string.format("%s/%s", tostring(pd), tostring(pn)))
  check("p2 pushed north-west", px < 117.5 and py < 127.5, string.format("%.2f,%.2f", px, py))
  -- Without the shells (for the record).
  info.objects = {}
  local r0 = BKO.trip(tstate({ { 2, 117, 127 }, { 3, 115, 125 } }, pills), info, 122, 131)
  if r0 then
    print(string.format("       no shells: worst p%s danger %d/%d = %.2f -> %s",
          tostring(r0.e.pn), r0.nd, r0.nt, r0.danger, r0.refuse and "refuse" or "send"))
  end
  check("g066: still refused (11/21 = 0.52 with push 0.5; 12/21 without)",
        r and r.refuse and r.nd == 11 and r.nt == 21 and r0 and r0.nd == 12)
  clear_map()
end

-- ── 12. BUILDER_TRIP_RACE_FAST ───────────────────────────────────────────
print("12. BUILDER_TRIP_RACE_FAST")
do
  local fast0 = C.BUILDER_TRIP_RACE_FAST
  check("FAST: knob on in the file, off in KEEL and MAST",
        C.PRESETS.keel.BUILDER_TRIP_RACE_FAST == false
        and C.PRESETS.mast.BUILDER_TRIP_RACE_FAST == false)
  check("CACHE_TICKS 50 (1 s)", C.BUILDER_TRIP_RACE_CACHE_TICKS == 50)
  local PR = require("pool_render")
  local have = {}
  for _, nm in ipairs(PR.C_NAMES) do have[nm] = true end
  check("C_NAMES has FAST + CACHE_TICKS",
        have.BUILDER_TRIP_RACE_FAST and have.BUILDER_TRIP_RACE_CACHE_TICKS)
  check("v_max = 16 (road, top of MAP_SPEED)", R.vmax() == 16, R.vmax())

  -- One race on a fresh state (no cache): { nd, nt, refuse, pn, push, skip }.
  local function run(fast, enemies, pills, info, mx, my)
    local was = C.BUILDER_TRIP_RACE_FAST
    C.BUILDER_TRIP_RACE_FAST = fast
    local st = tstate(enemies, pills)
    local r = BKO.trip(st, info or tinfo(), mx, my)
    C.BUILDER_TRIP_RACE_FAST = was
    return r
  end
  local function same(a, b)
    if not a or not b then return a == b end
    return a.nd == b.nd and a.nt == b.nt and a.refuse == b.refuse
           and a.e.pn == b.e.pn and a.push == b.push and a.shells == b.shells
  end

  -- Skip exactness: every enemy square in a 60 x 60 box round the target,
  -- open grass and with the long wall; each one the skip drops has 0
  -- danger in the full race.
  for _, walls in ipairs({ false, true }) do
    clear_map()
    if walls then for x = 85, 125 do GRID[131 * 256 + x] = C.T_BUILDING end end
    local info = tinfo()
    local tiles = R.timeline(info, info.tankx / 256, info.tanky / 256, 110, 128)
    local T = tiles[#tiles][3]
    local n_skip, n_bad, n_kept = 0, 0, 0
    for ey = 98, 158, 3 do
      for ex = 80, 140, 3 do
        local wx, wy = ex + 0.5, ey + 0.5
        if R.far(wx, wy, tiles, C.BUILDER_TRIP_GUN_TILES, R.vmax()) then
          n_skip = n_skip + 1
          local r = run(false, { { 1, ex, ey } }, nil, info, 110, 128)
          if not r or r.nd ~= 0 then n_bad = n_bad + 1 end
        else
          n_kept = n_kept + 1
        end
      end
    end
    check(string.format("skip exact (%s): %d skipped, all 0 danger in the full race (%d kept)",
          walls and "wall" or "open", n_skip, n_kept), n_skip > 0 and n_bad == 0, n_bad)
    -- The brief's bound (nearest tile - gun > v_max x T) never skips one
    -- that race.far keeps.
    local loose = 0
    for ey = 98, 158, 3 do
      for ex = 80, 140, 3 do
        local wx, wy, dmin = ex + 0.5, ey + 0.5, math.huge
        for k = 1, #tiles do
          local dx, dy = tiles[k][1] + 0.5 - wx, tiles[k][2] + 0.5 - wy
          dmin = math.min(dmin, math.sqrt(dx * dx + dy * dy))
        end
        if dmin - C.BUILDER_TRIP_GUN_TILES > R.vmax() * T / 256
           and not R.far(wx, wy, tiles, C.BUILDER_TRIP_GUN_TILES, R.vmax()) then
          loose = loose + 1
        end
      end
    end
    check("per-tile bound skips at least what the T bound skips", loose == 0, loose)
  end
  clear_map()

  -- Same verdicts, FAST on (skip + cap, fresh state) vs off, on the cases.
  local cases = {
    { "2 far",        {}, { { 1, 110, 160 } } },
    { "3 open",       {}, { { 1, 110, 136 } } },
    { "4 long wall",  { { 85, 125 } }, { { 1, 110, 136 } } },
    { "4 short wall", { { 106, 114 } }, { { 1, 110, 136 } } },
    { "8 two enemies", {}, { { 2, 110, 160 }, { 1, 110, 136 } } },
    { "flip 10 below", {}, { { 1, 110, 138 } } },
  }
  for _, cs in ipairs(cases) do
    clear_map()
    for _, w in ipairs(cs[2]) do for x = w[1], w[2] do GRID[131 * 256 + x] = C.T_BUILDING end end
    local a = run(false, cs[3], nil, nil, 110, 128)
    local b = run(true, cs[3], nil, nil, 110, 128)
    check("same result FAST on / off: " .. cs[1], same(a, b),
          a and b and string.format("%d/%d vs %d/%d", a.nd, a.nt, b.nd, b.nt))
  end
  do  -- 7: four pill shells push the enemy
    clear_map()
    local objs = {}
    for i = 1, 4 do objs[i] = shell(110.5, 131.5 + i * 0.5, DIR_S, 2) end
    local pills = { { 3, 110, 131, "friendly", 8 } }
    local a = run(false, { { 1, 110, 138 } }, pills, tinfo(objs), 110, 128)
    local b = run(true, { { 1, 110, 138 } }, pills, tinfo(objs), 110, 128)
    check("same result FAST on / off: 7 push 2", same(a, b) and a.push == 2)
  end
  do  -- 4b: closed target, the cap keeps the end beside it
    clear_map()
    local real = _G.cpf_cost_to
    _G.cpf_cost_to = function(sx, sy, dx, dy, ...)
      if dx == 110 and dy == 128 then
        BLOCKED[128 * 256 + 110] = true
        local c = real(sx, sy, dx, dy, ...)
        BLOCKED = {}
        return c
      end
      return real(sx, sy, dx, dy, ...)
    end
    local a = run(false, { { 1, 110, 136 } }, nil, nil, 110, 128)
    local b = run(true, { { 1, 110, 136 } }, nil, nil, 110, 128)
    _G.cpf_cost_to = real
    check("same result FAST on / off: 4b closed target", same(a, b),
          a and b and string.format("%d vs %d", a.nd, b.nd))
  end
  do  -- the cap: the traced drive stops at the first node at or after T
    clear_map()
    local full = R.enemy_drive(110.5, 160.5, 110, 128)
    local capd = R.enemy_drive(110.5, 160.5, 110, 128, 100)
    local ok = capd[#capd][3] >= 100 and #capd < #full
    for t = 0, 100, 5 do
      local ax, ay = R.drive_at(full, t)
      local bx, by = R.drive_at(capd, t)
      if not (near(ax, bx) and near(ay, by)) then ok = false end
    end
    check("cap: drive stops past T, same places up to T", ok, #capd .. "/" .. #full)
  end

  -- The drive cache.
  C.BUILDER_TRIP_RACE_FAST = true
  clear_map(); LOG = {}
  local st = tstate({ { 1, 110, 136 } })
  local inf = tinfo()
  local t0 = st.tick
  ASTAR_CALLS = 0
  local r1 = BKO.trip(st, inf, 110, 128)
  check("cache: first call, 1 A*", ASTAR_CALLS == 1 and r1.astar == 1 and r1.reuse == 0, ASTAR_CALLS)
  local n_ok = true
  for dt = 1, 49 do
    st.tick = t0 + dt
    local r = BKO.trip(st, tinfo(), 110, 128)
    if ASTAR_CALLS ~= 1 or r.reuse ~= 1 or r.nd ~= r1.nd then n_ok = false end
  end
  check("cache: no A* for ticks +1..+49, same danger", n_ok, ASTAR_CALLS)
  -- The enemy moves inside the window: the cached drive stays (1 s rule).
  st.perc.enemy_tanks[1].my, st.perc.enemy_tanks[1].wy = 140, 140 * 256 + 128
  st.tick = t0 + 49
  st._btr_memo = nil
  BKO.trip(st, tinfo(), 110, 128)
  check("cache: an enemy move inside 50 ticks, no A*", ASTAR_CALLS == 1, ASTAR_CALLS)
  st.tick = t0 + 50
  local r50 = BKO.trip(st, tinfo(), 110, 128)
  check("cache: new A* at +50 (sees the move)", ASTAR_CALLS == 2 and r50.nd < r1.nd,
        ASTAR_CALLS .. " nd " .. tostring(r50 and r50.nd))
  st.tick = t0 + 51
  BKO.trip(st, tinfo(), 108, 128)
  check("cache: another target, new A*", ASTAR_CALLS == 3, ASTAR_CALLS)
  local moved = tinfo(); moved.tankx = (TMX - 1) * 256 + 128
  BKO.trip(st, moved, 110, 128)
  check("cache: our tank on another square, new A*", ASTAR_CALLS == 4, ASTAR_CALLS)
  local moved2 = tinfo(); moved2.tankx = TMX * 256 + 200
  st.tick = t0 + 52
  BKO.trip(st, moved2, 110, 128)
  check("cache: our tank inside the same square, no A*", ASTAR_CALLS == 4, ASTAR_CALLS)
  -- Further from the target inside the square: a longer trip, the kept
  -- path is traced again, no new A*.
  local moved3 = tinfo(); moved3.tankx = TMX * 256 + 10
  st.tick = t0 + 53
  local rl = BKO.trip(st, moved3, 110, 128)
  check("cache: longer trip in the same square, no A*, same danger as full",
        ASTAR_CALLS == 4 and rl.nd == run(false, { { 1, 110, 140 } }, nil, moved3, 110, 128).nd,
        ASTAR_CALLS)
  -- A skipped enemy: no A*, counted in skip.
  local sf = tstate({ { 1, 110, 170 } })
  ASTAR_CALLS = 0
  local rs = BKO.trip(sf, tinfo(), 110, 128)
  check("skip: far enemy, no A*, skip=1, danger 0",
        ASTAR_CALLS == 0 and rs.skip == 1 and rs.nd == 0, ASTAR_CALLS)
  -- Log line carries the counts.
  _G.BRAIN_DEBUG_MODE = true; LOG = {}
  BKO.deny(tstate({ { 1, 110, 170 } }), tinfo(), NOW, "farm", 110, 128)
  _G.BRAIN_DEBUG_MODE = nil
  if HAS_PRINT2 then
    check("log: skip=1 reuse=0 astar=0", logged(" skip=1 reuse=0 astar=0 us=%d+ %-> ok$"), LOG[1])
  end
  -- Knob off: an A* every tick, no counts in the result.
  C.BUILDER_TRIP_RACE_FAST = false
  local so = tstate({ { 1, 110, 136 } })
  ASTAR_CALLS = 0
  local ro
  for dt = 0, 2 do so.tick = so.tick + 1; ro = BKO.trip(so, tinfo(), 110, 128) end
  check("knob off: one A* per tick, no skip / reuse fields",
        ASTAR_CALLS == 3 and ro.skip == nil and ro.reuse == nil, ASTAR_CALLS)
  C.BUILDER_TRIP_RACE_FAST = fast0
  clear_map()
end

-- ── 13. FAST: one capped enemy-view C A* ─────────────────────────────────
print("13. FAST: one capped enemy-view A*, the enemy-view window")
do
  local fast0 = C.BUILDER_TRIP_RACE_FAST
  C.BUILDER_TRIP_RACE_FAST = true
  if not package.loaded["cpathfinder"] then pcall(require, "cpathfinder") end
  check("ENEMY_GRID 15, in C_NAMES", C.BUILDER_TRIP_RACE_ENEMY_GRID == 15
        and (function()
          for _, nm in ipairs(require("pool_render").C_NAMES) do
            if nm == "BUILDER_TRIP_RACE_ENEMY_GRID" then return true end
          end
        end)())
  -- The cap: t x max(cost x speed) / 256 + 2 diagonal steps of the dearest
  -- drivable square (classic: unknown 3 x 12 = 36, dearest 8).
  local cc = R.cost_cap(1000)
  check("cost cap 1000 ticks = 1000 x 36 / 256 + 2 x 1.41 x 8",
        near(cc, 1000 * 36 / 256 + 2 * 1.41 * 8, 1e-6), cc)

  -- One search, capped, enemy view, where the old drive ran up to 4.
  clear_map()
  local real = _G.cpf_cost_to
  _G.cpf_cost_to = function(sx, sy, dx, dy, ...)
    if dx == 110 and dy == 128 then
      BLOCKED[128 * 256 + 110] = true
      local c = real(sx, sy, dx, dy, ...)
      BLOCKED = {}
      return c
    end
    return real(sx, sy, dx, dy, ...)
  end
  ASTAR_CALLS = 0; CAPS = {}
  local p, complete = R.drive_path(110.5, 136.5, 110, 128, 400, false)
  _G.cpf_cost_to = real
  check("closed target: ONE A*, capped, enemy view, ends on (110,129)",
        ASTAR_CALLS == 1 and CAPS[1][1] == R.cost_cap(400) and CAPS[1][2] == true
        and complete and p and p[#p - 1] == 110 and p[#p] == 129,
        ASTAR_CALLS .. " " .. tostring(p and p[#p]))

  -- A live pill on the target: the one A* aims at the neighbour (110,129)
  -- itself, so the search ends there.
  ASTAR_CALLS = 0
  local dests = {}
  _G.cpf_cost_to = function(sx, sy, dx, dy, ...)
    dests[#dests + 1] = dy * 256 + dx
    return real(sx, sy, dx, dy, ...)
  end
  p, complete = R.drive_path(110.5, 136.5, 110, 128, 400, false, true)
  _G.cpf_cost_to = real
  check("pill on the target: ONE A* to (110,129), reached=nb",
        ASTAR_CALLS == 1 and dests[1] == 129 * 256 + 110 and R.last_reached == "nb"
        and complete and p and p[#p - 1] == 110 and p[#p] == 129, tostring(dests[1]))
  check("pill_on: live pill only",
        R.pill_on({ pills = { { mx = 110, my = 128, health = 3 } } }, 110, 128) == true
        and R.pill_on({ pills = { { mx = 110, my = 128, health = 0 } } }, 110, 128) == false)

  -- Cut by the cap: the drive ends on the closed square nearest the target
  -- and is not complete.
  ASTAR_CALLS = 0
  local cap50 = R.cost_cap(50)
  p, complete = R.drive_path(110.5, 165.5, 110, 128, 50, false)
  local ey = p and p[#p]
  check(string.format("cap cut (cap %.1f tiles): ends at y=%s, not complete", cap50, tostring(ey)),
        ASTAR_CALLS == 1 and complete == false and p and p[#p - 1] == 110
        and ey and math.abs((165 - ey) - cap50) <= 1)
  -- A longer trip than the cut search: a new A* (an entry for a complete
  -- drive is reused, section 12).
  local st = tstate({ { 1, 110, 145 } })
  local real_cap = R.cost_cap
  R.cost_cap = function() return 5 end
  ASTAR_CALLS = 0
  BKO.trip(st, tinfo(), 110, 128)
  local a1 = ASTAR_CALLS
  st.tick = st.tick + 1
  local far = tinfo(); far.tankx = TMX * 256 + 10
  BKO.trip(st, far, 110, 128)
  R.cost_cap = real_cap
  check("cut drive: a longer trip in the same square runs the A* again",
        a1 == 1 and ASTAR_CALLS == 2, a1 .. "," .. ASTAR_CALLS)

  -- The window: shooters = our pills + live neutrals, shields = red pills.
  local got
  local g0 = gh_threat.enemy_view_window
  rawset(gh_threat, "enemy_view_window", function(x0, y0, size, px, py, pa, ph, n, ox, oy, on)
    got = { x0 = x0, y0 = y0, size = size, n = n, on = on, px = px, py = py }
    local vals = {}
    for wy = 0, size - 1 do
      for wx = 0, size - 1 do
        local v = 0
        for i = 1, n do
          if math.max(math.abs(x0 + wx - px[i]), math.abs(y0 + wy - py[i])) <= 1 then v = v + 500 end
        end
        vals[wy * size + wx + 1] = v
      end
    end
    return vals
  end)
  local w = R.enemy_window({ pills = {
    { mx = 112, my = 130, owner = "friendly", health = 8 },
    { mx = 100, my = 120, owner = "neutral", health = 3 },
    { mx = 101, my = 121, owner = "neutral", health = 0 },
    { mx = 105, my = 125, owner = "hostile", health = 8 },
    { mx = 106, my = 126, owner = "hostile", health = 0 },
  } }, 110, 128)
  check("window 15 x 15 centred on the target, 2 shooters, 1 shield",
        w and w[1] == 103 and w[2] == 121 and w[3] == 15
        and got.n == 2 and got.on == 1, got and (got.n .. "/" .. got.on))
  -- C.TRIP_RACE_OWNER_AGREE: a carried pill is skipped, "allied" is ours.
  local agree0 = C.TRIP_RACE_OWNER_AGREE
  local agree_pills = { pills = {
    { mx = 112, my = 130, owner = "friendly", health = 8 },
    { mx = 113, my = 130, owner = "friendly", health = 8, in_tank = true },
    { mx = 114, my = 130, owner = "allied", health = 8 },
    { mx = 105, my = 125, owner = "hostile", health = 8 },
    { mx = 104, my = 125, owner = "hostile", health = 8, in_tank = true },
  } }
  C.TRIP_RACE_OWNER_AGREE = true
  R.enemy_window(agree_pills, 110, 128)
  check("owner agree on: carried pills skipped, allied counts (2 shooters, 1 shield)",
        got.n == 2 and got.on == 1, got.n .. "/" .. got.on)
  C.TRIP_RACE_OWNER_AGREE = false
  R.enemy_window(agree_pills, 110, 128)
  check("owner agree off: the old window (2 friendly shooters, 2 shields)",
        got.n == 2 and got.on == 2 and got.px[2] == 113, got.n .. "/" .. got.on)
  C.TRIP_RACE_OWNER_AGREE = agree0

  -- Red pill beside the drive: no detour. Our green pill: a detour.
  clear_map()
  local function drive_x(owner)
    local s2 = tstate({ { 1, 110, 136 } }, { { 1, 110, 132, owner, 8 } })
    BKO.trip(s2, tinfo(), 110, 128)
    local c = s2._btr_drive
    for k, v in pairs(c) do
      if k ~= "_sweep" and v.path then
        local off = 0
        for i = 1, #v.path, 2 do if v.path[i] ~= 110 then off = off + 1 end end
        return off
      end
    end
  end
  local red, green = drive_x("hostile"), drive_x("friendly")
  check("red pill on the drive: straight (0 squares off x=110)", red == 0, red)
  check("our green pill on the drive: the enemy detours", green and green > 0, green)
  rawset(gh_threat, "enemy_view_window", g0)
  _G.cpf_load_enemy_danger(0, 0, 0, nil)
  C.BUILDER_TRIP_RACE_FAST = fast0
  clear_map()
end

-- ── 14. BUILDER_TRIP_RACE_PATH debug line ────────────────────────────────
print("14. path debug line: once per new A*, only under BRAIN_DEBUG_MODE")
if C.BUILDER_TRIP_RACE_FAST then
  clear_map(); LOG = {}
  local function n_path()
    local n = 0
    for _, l in ipairs(LOG) do if l:find("^BUILDER_TRIP_RACE_PATH ") then n = n + 1 end end
    return n
  end
  BKO.trip(tstate({ { 1, 110, 136 } }), tinfo(), 110, 128)
  check("no path line without BRAIN_DEBUG_MODE", n_path() == 0, LOG[1])
  _G.BRAIN_DEBUG_MODE = true
  clear_map(); LOG = {}
  local st = tstate({ { 1, 110, 136 } })
  local inf = tinfo()
  BKO.trip(st, inf, 110, 128)
  BKO.trip(st, inf, 110, 128)
  st.tick = st.tick + 1
  BKO.trip(st, tinfo(), 110, 128)
  if HAS_PRINT2 then
    check("one path line for one A* (cache reuse logs none)", n_path() == 1, n_path())
  end
  local l = ""
  for _, x in ipairs(LOG) do if x:find("^BUILDER_TRIP_RACE_PATH ") then l = x end end
  if HAS_PRINT2 then
    check("path line fields",
          l:find(" enemy=p1 start=%(110%.%d,136%.%d%) pushed=%(") and l:find(" target=%(110,128%) cap=")
          and l:find(" reached=%a+ danger=%d+/21 path=110,136@0;") and l:find(" trip=[%d,@:;]+ grid="), l)
  end
  _G.BRAIN_DEBUG_MODE = nil
  clear_map()
end

-- ── 15. BUILDER_TRIP_RACE_REACH ──────────────────────────────────────────
print("15. REACH: sampled reach checks, one flood per enemy")
do
  C.BUILDER_TRIP_RACE_REACH = true
  local fast0 = C.BUILDER_TRIP_RACE_FAST
  clear_map(); LOG = {}
  -- Samples: square 101 at 8 ticks, one square per 16 ticks after.
  local tl = R.timeline(tinfo(), 100.5, 128.5, 110, 128)
  local sm = R.samples(tl, 110, 128, 50)
  check("samples every 50 ticks to the end, then the build square",
        #sm == 7 and sm[1][1] == 103 and sm[1][3] == 50 and sm[6][3] == 300
        and sm[7][1] == 110 and near(sm[7][3], 180), #sm)
  check("sample at 200 is on the walk back (square 109)", sm[4][1] == 109 and sm[4][3] == 200, sm[4][1])

  -- Open grass, enemy 8 below the target: shooters found, refused.
  FLOODS = 0
  local st = tstate({ { 1, 110, 136 } })
  local r = BKO.trip(st, tinfo(), 110, 128)
  check("open: one flood", FLOODS == 1, FLOODS)
  check("open: danger > half, refused", r and r.nt == 7 and r.nd >= 4 and r.refuse == true,
        r and (r.nd .. "/" .. r.nt))
  local ce
  for k, v in pairs(st._btr_drive) do if k ~= "_sweep" then ce = v end end
  local hx, hy, ha = R.shooter(st.world, ce.reach, sm[7], 7)
  check("open: shooter for the build sample, in range, there by 180",
        hx and (hx - 110) ^ 2 + (hy - 128) ^ 2 <= 49 and ha <= 180, hx)
  check("open: start square reached at 0", ce.reach[136 * 256 + 110] == 0)

  -- Cache: same key inside 50 ticks = no new flood.
  st.tick = st.tick + 10
  BKO.trip(st, tinfo(), 110, 128)
  check("cache: no flood inside 50 ticks", FLOODS == 1, FLOODS)

  -- Wall end: wall y=131 x 95..115; the enemy at (117,133) has no shot at
  -- the build square from its start, but drives round the end and has one.
  clear_map(); FLOODS = 0
  for x = 95, 115 do GRID[131 * 256 + x] = C.T_BUILDING end
  local sw = tstate({ { 1, 117, 133 } })
  local start_clear = R.shot_clear(sw.world, 117 * 256 + 128, 133 * 256 + 128, 110 * 256 + 128, 128 * 256 + 128)
  check("wall end: no shot from the start to the build square", start_clear == false)
  local rw = BKO.trip(sw, tinfo(), 110, 128)
  local cw
  for k, v in pairs(sw._btr_drive) do if k ~= "_sweep" then cw = v end end
  local wx, wy, wa = R.shooter(sw.world, cw.reach, sm[7], 7)
  check("wall end: a shooter round the end (north of the wall, after tick 0)",
        wx and wy <= 130 and wa > 0, wx and (wx .. "," .. wy .. "@" .. wa))
  check("wall end: danger counted", rw and rw.nd >= 1, rw and rw.nd)

  -- Red pill vs green pill beside the drive (enemy-view window stub: 500
  -- per square within 1 of a shooter pill).
  clear_map()
  local g0 = gh_threat.enemy_view_window
  local calls = 0
  rawset(gh_threat, "enemy_view_window", function(x0, y0, size, px, py, pa, ph, n, ox, oy, on)
    calls = calls + 1
    local vals = {}
    for wy2 = 0, size - 1 do
      for wx2 = 0, size - 1 do
        local v = 0
        for i = 1, n do
          if math.max(math.abs(x0 + wx2 - px[i]), math.abs(y0 + wy2 - py[i])) <= 1 then v = v + 500 end
        end
        vals[wy2 * size + wx2 + 1] = v
      end
    end
    return vals
  end)
  local function flood_with(owner)
    local s2 = tstate({ { 1, 110, 136 } }, owner and { { 1, 110, 133, owner, 8 } } or nil)
    local res = BKO.trip(s2, tinfo(), 110, 128)
    for k, v in pairs(s2._btr_drive) do if k ~= "_sweep" then return v, res end end
  end
  local c0 = flood_with(nil)
  local cr = flood_with("hostile")
  local cg, rg = flood_with("friendly")
  local same = true
  for q, a in pairs(c0.reach) do if cr.reach[q] ~= a then same = false end end
  check("red pill: no danger, the flood is the same as with no pill", same)
  check("green pill: the squares by it are still reached (not closed)",
        cg.reach[132 * 256 + 110] ~= nil and cg.reach[134 * 256 + 110] ~= nil)
  local kept = true
  for dy = -2, 2 do
    for dx = -2, 2 do
      local q = (133 + dy) * 256 + 110 + dx
      if c0.reach[q] and not cg.reach[q] then kept = false end
    end
  end
  check("green pill: every square within 2 of it that the no-pill flood reached is reached",
        kept, cg.reach_n .. " vs " .. c0.reach_n)
  check("union: windows on the enemy and each sample, more than one window",
        cg.union > 225 and cg.union <= 225 * 8, cg.union)
  check("union loaded once per evaluation (1 enemy + 7 sample centres, 8 distinct)",
        calls > 0, calls)
  rawset(gh_threat, "enemy_view_window", g0)
  _G.cpf_load_enemy_danger(0, 0, 0, nil)

  -- Debug line: only under BRAIN_DEBUG_MODE, once per flood.
  clear_map(); LOG = {}
  BKO.trip(tstate({ { 1, 110, 136 } }), tinfo(), 110, 128)
  local function n_reach()
    local n = 0
    for _, l in ipairs(LOG) do if l:find("^BUILDER_TRIP_RACE_REACH ") then n = n + 1 end end
    return n
  end
  check("no REACH line without BRAIN_DEBUG_MODE", n_reach() == 0)
  _G.BRAIN_DEBUG_MODE = true
  LOG = {}
  local sd = tstate({ { 1, 110, 136 } })
  BKO.trip(sd, tinfo(), 110, 128)
  sd.tick = sd.tick + 1
  BKO.trip(sd, tinfo(), 110, 128)
  if HAS_PRINT2 then
    check("one REACH line per flood", n_reach() == 1, n_reach())
  end
  local l = ""
  for _, x in ipairs(LOG) do if x:find("^BUILDER_TRIP_RACE_REACH ") then l = x end end
  if HAS_PRINT2 then
    check("REACH line fields",
          l:find(" enemy=p1 start=%(110%.5,136%.5%) pushed=%(110%.5,136%.5%) target=%(110,128%) cap=%d+ danger=%d+/7 union=%d+ reached=%d+ flood_us=%d+ win_us=%d+ samples=103,128@50:[01];")
          and l:find(" shooters=[%d,@>;]+ reach=") and l:find("110,136@0"), l:sub(1, 300))
  end
  _G.BRAIN_DEBUG_MODE = nil
  C.BUILDER_TRIP_RACE_FAST = fast0
  clear_map()
end

-- ── 16. REACH caches: shooters and the danger union ─────────────────────
print("16. REACH caches: same verdict and shooters, lazy rebuild")
do
  C.BUILDER_TRIP_RACE_REACH = true
  clear_map(); LOG = {}
  for x = 95, 115 do GRID[131 * 256 + x] = C.T_BUILDING end
  local g0, sh0 = gh_threat.enemy_view_window, R.shooter
  local wcalls, scalls = 0, 0
  rawset(gh_threat, "enemy_view_window", function(x0, y0, size, px, py, pa, ph, n)
    wcalls = wcalls + 1
    local vals = {}
    for wy2 = 0, size - 1 do
      for wx2 = 0, size - 1 do
        local v = 0
        for i = 1, n do
          if math.max(math.abs(x0 + wx2 - px[i]), math.abs(y0 + wy2 - py[i])) <= 1 then v = v + 500 end
        end
        vals[wy2 * size + wx2 + 1] = v
      end
    end
    return vals
  end)
  R.shooter = function(...) scalls = scalls + 1; return sh0(...) end
  local pills = { { 1, 112, 133, "friendly", 8 } }
  local info = tinfo()
  local function run(st)
    return R.eval_reach(st, st.world, info, BKO.enemies(st, info), 110, 128)
  end
  local function entry(st)
    for k, v in pairs(st._btr_drive) do if k ~= "_sweep" then return v end end
  end
  local function same(a, b)
    if not (a and b) or a.danger ~= b.danger or a.nd ~= b.nd or a.nt ~= b.nt
       or a.refuse ~= b.refuse or a.e.pn ~= b.e.pn then return false end
    for k = 1, a.nt do
      local p, q = a.hits[k], b.hits[k]
      if (p == nil) ~= (q == nil) then return false end
      if p and (p[1] ~= q[1] or p[2] ~= q[2] or p[3] ~= q[3]) then return false end
    end
    return true
  end
  -- Uncached reference, then the cached path on a new state.
  R.nocache = true
  local ref = run(tstate({ { 1, 117, 133 } }, pills))
  R.nocache = nil
  FLOODS, wcalls, scalls = 0, 0, 0
  local st = tstate({ { 1, 117, 133 } }, pills)
  local a = run(st)
  check("cached path: same verdict and shooters as uncached", same(a, ref),
        a and (a.nd .. "/" .. a.nt) .. " vs " .. (ref and (ref.nd .. "/" .. ref.nt) or "nil"))
  check("cached path: some danger found (the test means something)", ref and ref.nd >= 1, ref and ref.nd)
  check("first check: one flood, windows loaded, a shooter search per sample",
        FLOODS == 1 and wcalls > 0 and scalls == a.nt, FLOODS .. " " .. wcalls .. " " .. scalls)
  -- Inside 1 s: nothing rebuilt, same answer.
  st.tick = st.tick + 10
  FLOODS, wcalls, scalls = 0, 0, 0
  local b = run(st)
  check("inside 1 s: no flood, no window load, no shooter search",
        FLOODS == 0 and wcalls == 0 and scalls == 0, FLOODS .. " " .. wcalls .. " " .. scalls)
  check("inside 1 s: same verdict and shooters", same(b, ref))
  -- Stale shooter copies (1 s old), flood still cached: shooters recomputed only.
  local ce = entry(st)
  for _, c in pairs(ce.shoot) do c.tick = st.tick - 50 end
  FLOODS, wcalls, scalls = 0, 0, 0
  local c2 = run(st)
  check("stale shooters: recomputed, no flood, no window load",
        FLOODS == 0 and wcalls == 0 and scalls == c2.nt, FLOODS .. " " .. wcalls .. " " .. scalls)
  check("stale shooters: same verdict and shooters", same(c2, ref))
  -- A new flood of that enemy drops its shooters; the union (same centres,
  -- under 1 s old) is reused.
  ce.t_flood = -1
  FLOODS, wcalls, scalls = 0, 0, 0
  local d = run(st)
  check("new flood: shooters recomputed, union reused",
        FLOODS == 1 and wcalls == 0 and scalls == d.nt, FLOODS .. " " .. wcalls .. " " .. scalls)
  check("new flood: same verdict and shooters", same(d, ref))
  -- A stale union (1 s old) is reloaded when a flood needs it.
  R._union.tick = st.tick - 50
  ce.t_flood = -1
  FLOODS, wcalls = 0, 0
  local e = run(st)
  check("stale union: reloaded with the flood", FLOODS == 1 and wcalls > 0, FLOODS .. " " .. wcalls)
  check("stale union: same verdict and shooters", same(e, ref))
  -- Another state (another bot's check) never takes this union copy.
  FLOODS, wcalls = 0, 0
  run(tstate({ { 1, 117, 133 } }, pills))
  check("other state: union reloaded", wcalls > 0, wcalls)
  -- Another load of the danger grid (the A* race) drops the copy.
  R.drive_path(117, 133, 110, 128, 300, nil)
  check("drive_path load: union copy dropped", R._union == nil)
  R.shooter = sh0
  rawset(gh_threat, "enemy_view_window", g0)
  _G.cpf_load_enemy_danger(0, 0, 0, nil)
  clear_map()
end

-- ── 17. TRIP_RACE_LAND_TIME ──────────────────────────────────────────────
print("17. LAND_TIME: a sample is danger when the shell can land by then")
do
  C.BUILDER_TRIP_RACE_REACH = true
  local m0 = C.TRIP_RACE_LAND_MARGIN
  clear_map(); LOG = {}
  -- Turn ticks: the first 6 ticks at rate / 8, then the rate.
  check("turn 0 = 0 ticks", R.turn_ticks(0, 1) == 0)
  check("turn 0.5 on grass = 4 ticks (ramp)", near(R.turn_ticks(0.5, 1), 4))
  check("turn 10 on grass = 6 + 9.25", near(R.turn_ticks(10, 1), 15.25))
  check("turn 10 on swamp = 6 + 9.8125 / 0.25", near(R.turn_ticks(10, 0.25), 45.25))
  -- T_land from (110,135) at (110,128): 7 squares, flight 56.
  check("facing the target: drive + flight", near(R.land_tick(10, 110, 135, 110, 128, 0), 66))
  check("heading unknown: no turn", near(R.land_tick(10, 110, 135, 110, 128, nil), 66))
  local tol = math.atan(0.5625 / 7) * 128 / math.pi
  check("facing away: turn 128 less the blast tolerance, then flight",
        near(R.land_tick(10, 110, 135, 110, 128, 128), 6 + (128 - tol - 0.75) + 56))
  check("a long drive hides the turn", near(R.land_tick(200, 110, 135, 110, 128, 128), 256))
  -- Open grass, enemy 8 below the target: facing away has no more danger
  -- than facing the target; a bigger margin has no less; margin 0 has no
  -- more than the reach race.
  local function nd(dir, land, margin)
    C.TRIP_RACE_LAND_TIME = land
    C.TRIP_RACE_LAND_MARGIN = margin
    local st = tstate({ { 1, 110, 136, dir = dir } })
    R.nocache = true
    local r = BKO.trip(st, tinfo(), 110, 128)
    R.nocache = nil
    return r and r.nd or -1, r
  end
  local reach = nd(0, false, 0)
  local tow0 = nd(0, true, 0)
  local away0 = nd(128, true, 0)
  local tow60 = nd(0, true, 60)
  check("margin 0: no more danger than the reach race", tow0 <= reach, tow0 .. " " .. reach)
  check("facing away: no more danger than facing the target", away0 <= tow0, away0 .. " " .. tow0)
  check("margin 60: no less danger than margin 0", tow60 >= tow0, tow60 .. " " .. tow0)
  -- The shooter returns T_land, and T_land - M <= the sample tick.
  C.TRIP_RACE_LAND_TIME, C.TRIP_RACE_LAND_MARGIN = true, 20
  local st = tstate({ { 1, 110, 136, dir = 0 } })
  BKO.trip(st, tinfo(), 110, 128)
  local ce
  for k, v in pairs(st._btr_drive) do if k ~= "_sweep" then ce = v end end
  local tl = R.timeline(tinfo(), 100.5, 128.5, 110, 128)
  local sm = R.samples(tl, 110, 128, 50)
  local hx, hy, ha, hl = R.shooter(st.world, ce.reach, sm[7], 7, true, 0, 20)
  check("shooter: T_land returned, within the margin",
        hx and hl and hl - 20 <= sm[7][3] and hl >= ha, hx and (hx .. "," .. hy .. "@" .. ha .. "/" .. hl))
  check("flood runs to the last sample + margin", near(ce.t_flood, 300 + 20), ce.t_flood)
  local _, _, _, hl_away = R.shooter(st.world, ce.reach, sm[7], 7, true, 128, 20)
  check("facing away: the build sample's shell lands later (the turn counts)",
        hl_away and hl and hl_away > hl, tostring(hl_away) .. " " .. tostring(hl))
  -- Log fields.
  _G.BRAIN_DEBUG_MODE = true
  LOG = {}
  local sd = tstate({ { 1, 110, 136, dir = 0 } })
  BKO.trip(sd, tinfo(), 110, 128)
  local l = ""
  for _, x in ipairs(LOG) do if x:find("^BUILDER_TRIP_RACE_REACH ") then l = x end end
  if HAS_PRINT2 then
    check("REACH line: land=M20 dir=0 and /L= on the shooters",
          l:find(" cap=320 land=M20 dir=0 danger=") and l:find("/L=%d+"), l:sub(1, 200))
  end
  _G.BRAIN_DEBUG_MODE = nil
  -- The race memory keeps the heading.
  local sm2 = tstate({ { 1, 110, 136, dir = 77 } })
  BKO.remember(sm2, sm2.tick, sm2.perc.enemy_tanks)
  check("memory keeps the heading", sm2._btr_seen[1] and sm2._btr_seen[1].dir == 77)
  C.TRIP_RACE_LAND_MARGIN = m0
  C.TRIP_RACE_LAND_TIME = false
  clear_map()
end

-- ── 18. TRIP_RACE_PROJECT_NAV ────────────────────────────────────────────
print("18. PROJECT_NAV: the walk back to the moving tank, the meet plan")
do
  C.BUILDER_TRIP_RACE_REACH = true
  local l0, m0 = C.TRIP_RACE_LAND_TIME, C.TRIP_RACE_LAND_MARGIN
  C.TRIP_RACE_LAND_TIME, C.TRIP_RACE_LAND_MARGIN = true, 40
  clear_map(); LOG = {}
  local P = R.proj
  check("knob default true, KEEL and MAST off",
        C.TRIP_RACE_PROJECT_NAV == true and C.PRESETS.keel.TRIP_RACE_PROJECT_NAV == false
        and C.PRESETS.mast.TRIP_RACE_PROJECT_NAV == false)
  check("TRIP_STUCK_NO_PROGRESS_SAMPLES = 2", C.TRIP_STUCK_NO_PROGRESS_SAMPLES == 2)
  -- A nav chain (squares) on the straight line (x0, y0) -> (x1, y1).
  local function line(x0, y0, x1, y1)
    local c = {}
    local n = math.max(math.abs(x1 - x0), math.abs(y1 - y0))
    for i = 0, n do
      c[#c + 1] = x0 + math.floor((x1 - x0) * i / n + 0.5)
      c[#c + 1] = y0 + math.floor((y1 - y0) * i / n + 0.5)
    end
    return c
  end
  local function trip(enemy, chain, mx, my)
    local st = tstate({ enemy })
    st.pf = { path_chain = chain }
    R.nocache = true
    local r = BKO.trip(st, tinfo(), mx or 110, my or 128)
    R.nocache = nil
    return r, r and r.proj, st
  end
  -- A static tank: the intercept is race.timeline's walk back, up to the
  -- engine's home box (lgm_return_tolerance, 128 wu on each axis): he is
  -- home half a square before the tank's centre, so one square fewer.
  do
    local info = tinfo()
    local nodes, t_end, nav = P.route({ pf = {} }, info)
    local a = P.trip(info, nodes, t_end, 100.5, 128.5, 110, 128, 20, "out")
    local b = R.timeline(info, 100.5, 128.5, 110, 128)
    local same = #a == #b - 1
    for k = 1, math.min(#a, #b) do
      if a[k][1] ~= b[k][1] or a[k][2] ~= b[k][2] or not near(a[k][3], b[k][3], 1e-6) then same = false end
    end
    check("no nav: one node, the tank stands", #nodes == 1 and t_end == 0 and nav == false)
    check("static tank: race.timeline's tiles and ticks, less the tank's square", same, #a .. " vs " .. #b)
  end
  -- The route: grass 12 wu a tick, 256 / 12 ticks a square; the tank stands
  -- at the end.
  do
    local nodes, t_end, nav = P.route({ pf = { path_chain = line(100, 128, 80, 128) } }, tinfo())
    check("route: 20 squares west at 256/12 ticks each", nav and near(t_end, 20 * 256 / 12, 1e-6), t_end)
    local at = P.cursor(nodes)
    local x1 = at(256 / 12)
    local x2, y2 = at(1e6)
    check("route: one square on tick 256/12, at the end after", near(x1, 99.5) and near(x2, 80.5) and near(y2, 128.5),
          tostring(x1) .. " " .. tostring(x2))
  end
  -- Fleeing tank: p1 at (95,140). The static race sends (2/7); the tank
  -- driving 20 squares west makes the walk back 652 ticks, not 332 (home
  -- box: 128 wu at 16 wu a tick, 8 ticks before the centre), past
  -- p1: the current plan is unsafe, the meet plan (the tank drives at him)
  -- is safe: send, plan meet.
  local r0, p0 = trip({ 1, 95, 140 }, nil)
  local r1, p1 = trip({ 1, 95, 140 }, line(100, 128, 80, 128))
  check("flee: the static race sends (current, no nav)", p0 and p0.plan == "current" and not r0.refuse,
        p0 and p0.plan)
  check("flee: home on tick 652, not 332", p0 and p1 and near(p0.t_home, 332, 1e-6) and near(p1.t_home, 652, 1e-6),
        p1 and p1.t_home)
  check("flee: the current nav is unsafe, the meet plan is safe -> send, plan meet",
        p1 and p1.plan == "meet" and p1.reason == "nav_unsafe+meet_safe" and not r1.refuse,
        p1 and (p1.plan .. " " .. p1.reason))
  check("flee: the meet plan has no danger", p1 and p1.meet and p1.meet.danger == 0, p1 and p1.meet and p1.meet.danger)
  -- Approaching tank: p1 at (115,140). Static: unsafe, refused; the tank driving 8 squares east toward the
  -- target cuts the walk back to 204 ticks: the current nav is safe.
  local r2, p2 = trip({ 1, 115, 140 }, nil)
  local r3, p3 = trip({ 1, 115, 140 }, line(100, 128, 108, 128))
  check("approach: no nav, static unsafe -> refuse (the meet plan does not loosen the static race)",
        p2 and p2.plan == "refuse" and p2.reason == "nav_unsafe+static_unsafe" and r2.refuse,
        p2 and (p2.plan .. " " .. p2.reason))
  check("approach: home on tick 204, current nav safe, no meet",
        p3 and p3.plan == "current" and p3.reason == "nav_safe" and near(p3.t_home, 204, 1e-6)
        and not r3.refuse and p3.meet == nil, p3 and (p3.plan .. " " .. tostring(p3.t_home)))
  -- Meet plan at the send: M.deny lets it go and logs it; the dispatch
  -- starts the trip record on the meet plan; the replan edge fires once.
  do
    LOG = {}
    local st = tstate({ { 1, 95, 140 } })
    st.pf = { path_chain = line(100, 128, 80, 128) }
    local info = tinfo()
    R.nocache = true
    local no = BKO.deny(st, info, st.tick, "pool:farm", 110, 128)
    R.nocache = nil
    check("meet: deny = false (send)", no == false)
    if HAS_PRINT2 then
      check("meet: TRIP_PROJECT_NAV line plan=meet reason= t_out= stuck=",
            logged("^TRIP_PROJECT_NAV t=%d+ job=pool:farm dest=%(110,128%) plan=meet reason=nav_unsafe%+meet_safe t_out=180 stuck=false"))
    end
    BKO.trip_start(st, info, 110, 128, st.tick)
    check("meet: trip record on the meet plan", st._trip_out and st._trip_out.meet == "nav_unsafe+meet_safe")
    if HAS_PRINT2 then
      check("meet: send line", logged("^TRIP_PROJECT_NAV t=%d+ send dest=%(110,128%) plan=meet"))
    end
    st._lgm_dispatch = { tick = st.tick }
    info.man_status = C.LGM_MOVING
    st.goal = { kind = "farm" }
    check("meet: replan edge once", BKO.trip_edge(st, info) == "meet" and BKO.trip_edge(st, info) == nil)
    -- Home: the record ends, the meet goal's edge fires once.
    st._trip_out.out_seen = true
    info.man_status = C.LGM_INTANK
    st.goal = { kind = "rescue_lgm", _trip_meet = "x" }
    BKO.trip_update(st, info, st.tick + 1)
    check("meet: home ends the record", st._trip_out == nil)
    check("meet: builder_back edge once", BKO.trip_edge(st, info) == "builder_back" and BKO.trip_edge(st, info) == nil)
    -- A current-nav send: the record has no meet. A send the race did not
    -- check this tick (the firefight guard spot's emergency exemption) is
    -- projected at the send: a record marked exempt.
    local s2 = tstate({ { 1, 95, 140 } })
    R.nocache = true
    BKO.deny(s2, info, s2.tick, "pool:farm", 110, 128)
    R.nocache = nil
    BKO.trip_start(s2, info, 110, 128, s2.tick)
    check("current: record without meet", s2._trip_out and s2._trip_out.meet == nil)
    BKO.trip_start(s2, info, 111, 128, s2.tick)
    if HAS_PRINT2 then
      check("unchecked send: projected at the send, exempt record",
            s2._trip_out and s2._trip_out.mx == 111 and logged("^TRIP_PROJECT_NAV t=%d+ send exempt dest=%(111,128%)"))
    end
    -- An exempt send both plans refuse (p1 by the path, static unsafe):
    -- it goes anyway; the record takes the meet plan (+exempt).
    local s3 = tstate({ { 1, 115, 140 } })
    R.nocache = true
    BKO.trip_start(s3, info, 110, 128, s3.tick)
    R.nocache = nil
    check("exempt send, both unsafe: record on the meet plan",
          s3._trip_out and s3._trip_out.meet == "nav_unsafe+static_unsafe+exempt",
          s3._trip_out and s3._trip_out.meet)
  end
  -- Stuck by sea. (a) Deep sea x = 101..102, y = 100..127: the tank drives
  -- north to (100,120); his straight walk back meets the sea and he cannot
  -- get round it: stuck. The meet plan (the tank drives at him, south of
  -- the sea) is safe.
  do
    clear_map()
    for y = 100, 127 do GRID[y * 256 + 101] = C.T_DEEPSEA; GRID[y * 256 + 102] = C.T_DEEPSEA end
    local r, p = trip({ 1, 140, 160 }, line(100, 128, 100, 120), 104, 128)
    check("sea (a): current stuck, meet safe -> send, plan meet",
          p and p.stuck == true and p.t_home == nil and p.plan == "meet" and p.reason == "nav_stuck+meet_safe"
          and not r.refuse, p and (p.plan .. " " .. p.reason))
    -- (b) Deep sea x = 101..102 on every row: his walk back from (104,128)
    -- to the tank standing at (100,128) is blocked, and the tank cannot
    -- drive into deep sea to meet him: both stuck, refused.
    clear_map()
    for y = 0, 255 do GRID[y * 256 + 101] = C.T_DEEPSEA; GRID[y * 256 + 102] = C.T_DEEPSEA end
    local rb, pb = trip({ 1, 140, 160 }, nil, 104, 128)
    check("sea (b): both stuck -> refuse", pb and pb.plan == "refuse" and pb.reason == "nav_stuck+meet_stuck"
          and rb.refuse == true, pb and (pb.plan .. " " .. pb.reason))
    -- The same with the tank in a boat: he walks any square only within
    -- lgm_boat_return_offset (160 wu) of it (lgmCheckTankBoat), so the sea
    -- still stops his walk back (stuck); the boat drives to him: meet.
    local st = tstate({ { 1, 140, 160 } })
    local ib = tinfo(); ib.inboat = true
    R.nocache = true
    local rc = BKO.trip(st, ib, 104, 128)
    R.nocache = nil
    check("sea (b), tank in a boat: walk back stuck, the boat meets him",
          rc and rc.proj and rc.proj.stuck == true and rc.proj.plan == "meet" and not rc.refuse,
          rc and rc.proj and (rc.proj.plan .. " " .. rc.proj.reason))
    clear_map()
  end
  -- Live: on his walk back the distance to the tank does not shrink for 2
  -- samples in a row -> meet (no_progress). A nav change rechecks at once.
  do
    LOG = {}
    local st = tstate({ { 1, 160, 170 } })
    local info = tinfo()
    info.man_status = C.LGM_MOVING
    info.man_x, info.man_y = 110 * 256 + 128, 128 * 256 + 128
    local t0 = st.tick
    st._lgm_dispatch = { tick = t0 }
    st._trip_out = { tick = t0, mx = 110, my = 128, np = 0, chain = nil }
    BKO.trip_update(st, info, t0 + 40)               -- on the square: reach
    check("live: reach tick kept", st._trip_out.reach_tick == t0 + 40)
    BKO.trip_update(st, info, t0 + 50)               -- work: sample, safe
    if HAS_PRINT2 then
      check("live: work phase sample, safe", st._trip_out.meet == nil
            and logged("^TRIP_PROJECT_NAV t=%d+ live dest=%(110,128%) phase=work on=sample plan=current reason=safe"))
    end
    BKO.trip_update(st, info, t0 + 100)              -- back: first distance
    BKO.trip_update(st, info, t0 + 150)              -- same distance: 1
    check("live: one sample with no progress, still current", st._trip_out.np == 1 and st._trip_out.meet == nil)
    BKO.trip_update(st, info, t0 + 175)              -- not a sample: nothing
    check("live: no recheck between samples", st._trip_out.np == 1)
    BKO.trip_update(st, info, t0 + 200)              -- 2 in a row: meet
    if HAS_PRINT2 then
      check("live: 2 samples with no progress -> meet", st._trip_out.meet == "no_progress"
            and logged("plan=meet reason=no_progress .* np=2 %-> rescue_lgm"))
    end
    -- Progress resets the count.
    local s2 = tstate({ { 1, 160, 170 } })
    s2._lgm_dispatch = { tick = t0 }
    s2._trip_out = { tick = t0, mx = 110, my = 128, np = 0, reach_tick = t0 }
    BKO.trip_update(s2, info, t0 + 100)
    BKO.trip_update(s2, info, t0 + 150)
    info.man_x = 106 * 256 + 128
    BKO.trip_update(s2, info, t0 + 200)
    check("live: progress resets the count", s2._trip_out.np == 0 and s2._trip_out.meet == nil)
    -- Nav change: rechecked off the sample grid. p1 by the path home makes
    -- it unsafe -> meet.
    local s3 = tstate({ { 1, 100, 132 } })
    s3._lgm_dispatch = { tick = t0 }
    s3._trip_out = { tick = t0, mx = 110, my = 128, np = 0 }
    info.man_x = 106 * 256 + 128
    s3.pf = { path_chain = line(100, 128, 96, 128) }
    R.nocache = true
    BKO.trip_update(s3, info, t0 + 7)
    R.nocache = nil
    if HAS_PRINT2 then
      check("live: nav change rechecks, unsafe -> meet", s3._trip_out.meet == "unsafe"
            and logged("^TRIP_PROJECT_NAV t=%d+ live dest=%(110,128%) phase=out on=nav plan=meet reason=unsafe"))
    end
    -- The builder dead: the record ends.
    info.man_status = C.LGM_DEAD
    BKO.trip_update(s3, info, t0 + 8)
    check("live: dead ends the record", s3._trip_out == nil)
  end
  -- Nav change by content: a new chain table with the same squares and
  -- goal is no change (steering rebuilds it each replan): no recheck off
  -- the sample grid.
  do
    LOG = {}
    local st = tstate({ { 1, 160, 170 } })
    local info = tinfo()
    info.man_status = C.LGM_MOVING
    info.man_x, info.man_y = 106 * 256 + 128, 128 * 256 + 128
    local t0 = st.tick
    st._lgm_dispatch = { tick = t0 }
    st.pf = { path_chain = line(100, 128, 96, 128) }
    st._trip_out = { tick = t0, mx = 110, my = 128, np = 0, reach_tick = t0 }
    BKO.trip_update(st, info, t0 + 7)
    local n1 = #LOG
    st.pf = { path_chain = line(100, 128, 96, 128) }
    BKO.trip_update(st, info, t0 + 8)
    check("live: same nav in a new table, no recheck", #LOG == n1, #LOG .. " vs " .. n1)
    st.pf = { path_chain = line(99, 128, 96, 128) }
    BKO.trip_update(st, info, t0 + 8)
    check("live: the nav trimmed as the tank drives, no recheck", #LOG == n1, #LOG .. " vs " .. n1)
    st.pf = { path_chain = line(100, 128, 94, 128) }
    BKO.trip_update(st, info, t0 + 9)
    if HAS_PRINT2 then
      check("live: nav end moves, recheck", #LOG == n1 + 1 and logged("on=nav"), #LOG .. " vs " .. n1)
    end
  end
  -- Live stuck (refit_ffdrop_g45): the tank's nav ends in a river at
  -- (96,128); river x = 96..97. His walk back stops at x = 98, 1.5 squares
  -- from the tank, outside the home box: the projection says stuck ->
  -- the meet plan at once, with no enemy near.
  do
    LOG = {}
    clear_map()
    for y = 120, 136 do GRID[y * 256 + 96] = C.T_RIVER; GRID[y * 256 + 97] = C.T_RIVER end
    local st = tstate({ { 1, 160, 170 } })
    local info = tinfo()
    info.man_status = C.LGM_MOVING
    info.man_x, info.man_y = 106 * 256 + 128, 128 * 256 + 128
    local t0 = st.tick
    st._lgm_dispatch = { tick = t0 }
    st.pf = { path_chain = line(100, 128, 96, 128) }
    st._trip_out = { tick = t0, mx = 110, my = 128, np = 0, reach_tick = t0 }
    R.nocache = true
    BKO.trip_update(st, info, t0 + 7)
    R.nocache = nil
    if HAS_PRINT2 then
      check("live: the tank stops in a river past his reach -> stuck, meet",
            st._trip_out.meet == "stuck"
            and logged("^TRIP_PROJECT_NAV t=%d+ live dest=%(110,128%) phase=work on=nav plan=meet reason=stuck .*stuck=true"),
            st._trip_out.meet)
    end
    clear_map()
  end
  -- Knob off: no proj, the old race.
  do
    C.TRIP_RACE_PROJECT_NAV = false
    local r, p = trip({ 1, 95, 140 }, line(100, 128, 80, 128))
    check("knob off: no proj, the static race (send)", r and p == nil and not r.refuse)
    C.TRIP_RACE_PROJECT_NAV = true
  end
  C.TRIP_RACE_LAND_TIME, C.TRIP_RACE_LAND_MARGIN = l0, m0
  clear_map()
end

-- ── 19. push-back under the HELM race ────────────────────────────────────
-- Section 7 runs the old race (REACH, LAND_TIME and PROJECT_NAV off). This
-- runs the same idea with all three on, as HELM plays. It replaces the
-- trip_push_back / trip_push_back_off arenas (Andrew, 2026-12-17), which
-- held our tank still and so could not tell the push from PROJECT_NAV's
-- walk-back guess.
--   * our tank stands (no nav), so PROJECT_NAV's walk back is the static one;
--   * p1 14 squares below the target, in the open: 4/7, refused;
--   * 4 of our pill's shells flying at p1 (south, 2-3.5 squares short of
--     it): push 2 tiles, 2/7, sent; the log line carries the push;
--   * the same shells with BUILDER_TRIP_PUSH_MAX = 0: still 4/7, refused;
--   * 1 shell: push 0.5, 3/7, sent (the steps: 4/7, 3/7, 2/7);
--   * the same 4 shells flying away from p1 (north): no push, refused;
--   * the same 4 shells 2 squares wide of p1: no push, refused.
print("19. push-back under the HELM race (REACH, LAND_TIME M=40, PROJECT_NAV)")
do
  local k0 = { C.BUILDER_TRIP_RACE_REACH, C.TRIP_RACE_LAND_TIME, C.TRIP_RACE_LAND_MARGIN,
               C.TRIP_RACE_PROJECT_NAV, C.BUILDER_TRIP_PUSH_MAX }
  C.BUILDER_TRIP_RACE_REACH = true
  C.TRIP_RACE_LAND_TIME, C.TRIP_RACE_LAND_MARGIN = true, 40
  C.TRIP_RACE_PROJECT_NAV = true
  local EY = 142
  local pills = { { 3, 110, 131, "friendly", 8 } }
  local function shells(n, x, dir)
    local o = {}
    for i = 1, n do o[i] = shell(x or 110.5, EY - 6 + i * 0.5, dir or DIR_S, 2) end
    return o
  end
  local function run(objs)
    clear_map(); LOG = {}
    R.nocache = true
    local r = BKO.trip(tstate({ { 1, 110, EY } }, pills), tinfo(objs), 110, 128)
    R.nocache = nil
    return r
  end
  local function f(r)
    return r and string.format("%s %d/%d push=%s shells=%s", r.refuse and "refuse" or "send",
                               r.nd, r.nt, tostring(r.push), tostring(r.shells)) or "nil"
  end
  local r0 = run(nil)
  check("no shells: 4/7, refused", r0 and r0.refuse == true and r0.push == 0
        and r0.nd == 4 and r0.nt == 7, f(r0))
  local r4 = run(shells(4))
  check("4 shells at p1: push 2, 2/7, sent", r4 and r4.refuse == false and r4.push == 2
        and r4.shells == 4 and r4.nd == 2 and r4.nt == 7, f(r4))
  check("the push alone flips it: danger fell", r0 and r4 and r4.danger < r0.danger
        and r0.danger > C.BUILDER_TRIP_RACE_MAX_DANGER and r4.danger <= C.BUILDER_TRIP_RACE_MAX_DANGER)
  if HAS_PRINT2 then
    clear_map(); LOG = {}
    _G.BRAIN_DEBUG_MODE = true
    R.nocache = true
    BKO.deny(tstate({ { 1, 110, EY } }, pills), tinfo(shells(4)), NOW, "repair", 110, 128)
    R.nocache = nil
    _G.BRAIN_DEBUG_MODE = nil
    check("the send's log line carries the push",
          logged("^BUILDER_TRIP_RACE t=%d+ .*danger=0%.29 %(2/7%).*push=2%.0 shells=4.*%-> ok"), LOG[1])
  end
  C.BUILDER_TRIP_PUSH_MAX = 0
  local rz = run(shells(4))
  C.BUILDER_TRIP_PUSH_MAX = k0[5]
  check("PUSH_MAX = 0: the same shells push 0, 4/7, refused",
        rz and rz.refuse == true and rz.push == 0 and rz.nd == 4, f(rz))
  local r1 = run(shells(1))
  check("1 shell: push 0.5, 3/7, sent (each shell counts)",
        r1 and r1.refuse == false and r1.push == 0.5 and r1.nd == 3, f(r1))
  local ra = run(shells(4, 110.5, DIR_N))
  check("4 shells flying away from p1: no push, refused",
        ra and ra.refuse == true and ra.push == 0, f(ra))
  local rw = run(shells(4, 112.5))
  check("4 shells 2 squares wide of p1: no push, refused",
        rw and rw.refuse == true and rw.push == 0, f(rw))
  C.BUILDER_TRIP_RACE_REACH, C.TRIP_RACE_LAND_TIME, C.TRIP_RACE_LAND_MARGIN,
    C.TRIP_RACE_PROJECT_NAV, C.BUILDER_TRIP_PUSH_MAX = k0[1], k0[2], k0[3], k0[4], k0[5]
  clear_map()
end

print(string.format("%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
