-- =========================================================================
-- test_base_shield_v2.lua -- standalone unit tests (2026-12-06) for
-- C.BASE_SHIELD_V2_PLAN (G1, base_shield_v2.lua M.plan): the park point
-- first, then ONE wall on a pad neighbour square on its shell ray (Andrew:
-- "we'll always need just one square beside the tank").
--   1. knobs: default true, KEEL and MAST false, C_NAMES.
--   2. A: range is inclusive (centre distance <= 2048), both sides.
--   3. the corner case: pad (102,131), pill (101,132): one wall, park point
--      covered, 7 of 8 neighbours (the most here).
--   4. every pill offset in range (open grass): full margin, part margin,
--      none. Printed as a table; the "none" set is the pill touching a pad
--      side or corner square.
--   5. the wall is always a pad neighbour, at most one.
--   6. D: a standing ring wall is reused (no new wall).
--   7. D: no wall on river, boat, deep sea, a mined square, a base, a pill.
--   8. D: forest is weak cover: grass first; forest only when nothing else.
--   9. D: the wall keeps the tank a way off the pad.
--  10. D: the wall is not on another hostile pill's ray when it can be.
--  11. exact sim only (item 9); keyed caches (item 8); keyed skip log.
--  12. base_shield_pick: v2 for any distance and anger (items 1, 2, 5);
--      a pill whose shells reach no grid point needs no shield.
--  13. park kept through dispatch (item 3); cover forest protected from
--      every harvest path (item 4); T_BOAT (item 6).
--  14. steering parks on the v2 point with CLOSE_PARK off.
--  15. C.BSV2_PLAN_APPROACH_COVER: tank east -> wall (102,132), north ->
--      (101,131), knob off / side unknown -> today's pick; side kept on the
--      pad; cache keyed by side; a standing wall still reused.
-- The shell walk is the Lua port of the engine walk from
-- test_base_shield_close_pill.lua.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_base_shield_v2.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local LOG = {}
-- the opt/ copy has its print2 calls stripped (no strip.sh beside it):
-- log-line checks run only where the source still prints them
local IN_OPT = io.open("strip.sh", "r") == nil
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })
_G.print2 = function(s) LOG[#LOG + 1] = tostring(s) end

_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
if math.atan2 then
  local _a1, _a2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _a1(y) else return _a2(y, x) end end
end

_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE, _G.OBJECT_NEUTRAL = 1, 2
_G.BUILDMODE_FARM, _G.BUILDMODE_ROAD, _G.BUILDMODE_BUILD = 1, 2, 3
_G.BUILDMODE_PBOX, _G.BUILDMODE_MINE = 4, 5
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.KIND_NORMAL = 0
_G.cpf_estimate_tank_travel_ticks = function() return 50 end

local GRASS = 7
local TER = {}
_G.get_terrain = function(mx, my) return TER[my * 256 + mx] or GRASS end
_G.cpf_lgm_walk_path = function(sx, sy, dx, dy, bx, by, maxt, stuck, out)
  local x, y = sx * 256 + 128, sy * 256 + 128
  local tx, ty = dx * 256 + 128, dy * 256 + 128
  local n = 0
  while (x ~= tx or y ~= ty) and n < maxt do
    if x ~= tx then x = x + (tx > x and 16 or -16)
    else y = y + (ty > y and 16 or -16) end
    n = n + 1
    out[n * 2 - 1], out[n * 2] = x, y
  end
  return n
end
_G.cpf_lgm_travel_ticks_map = function(sx, sy, dx, dy)
  return (math.abs(sx - dx) + math.abs(sy - dy)) * 16
end

-- Engine pill-shell walk (classic rules: shell_speed 32, shell_start_add 5,
-- shell_life 8, pill_fire_length 8.375, tank_hit_radius 112). utilCalcAngle
-- aim, utilCalcDistance start offset, 24.8 step, tank circle before the
-- square on each step (brain_pathfinder.c simulate_shot_walk_tanks).
local R2PI = 2.0 * 3.14159
local function rnd(v) if v >= 0 then return math.floor(v + 0.5) else return -math.floor(-v + 0.5) end end
local function calc_angle(x1, y1, x2, y2)
  local gx, gy = math.abs(x2 - x1), math.abs(y2 - y1)
  local a = (gy ~= 0) and math.atan(gx / gy) or math.pi / 2
  local r = (256.0 / 360.0) * ((a / R2PI) * 360.0)
  if x2 - x1 <= 0 and y2 - y1 <= 0 then r = 256.0 - r
  elseif x2 - x1 > 0 and y2 - y1 >= 0 then r = 128.0 - r
  elseif x2 - x1 <= 0 and y2 - y1 >= 0 then r = r + 128.0 end
  return r
end
local SIM_CALLS = 0
_G.cpf_simulate_shot_with_tanks = function(ox, oy, tx, ty, shooter, sight, tanks, owner)
  SIM_CALLS = SIM_CALLS + 1
  local ang = calc_angle(ox, oy, tx, ty) - 64
  if ang < 0 then ang = ang + 256.0 end
  local d = ((360.0 / 256.0) * ang / 360.0) * R2PI
  local x = ox + 5 * rnd(32 * math.cos(d))
  local y = oy + 5 * rnd(32 * math.sin(d))
  local xs, ys = rnd(32 * math.cos(d) * 256.0), rnd(32 * math.sin(d) * 256.0)
  local xa, ya = 0, 0
  local out = { { mx = math.floor(ox / 256), my = math.floor(oy / 256), hit_type = 0, hit_id = 0 } }
  local lx, ly = out[1].mx, out[1].my
  local mx, my = math.floor(x / 256), math.floor(y / 256)
  if mx ~= lx or my ~= ly then
    out[#out + 1] = { mx = mx, my = my, hit_type = 0, hit_id = 0 }; lx, ly = mx, my
  end
  for _ = 1, 1 + math.floor(8 * 8.375) - 5 do
    xa, ya = xa + xs, ya + ys
    local xm, ym = math.floor(xa / 256), math.floor(ya / 256)
    xa, ya = xa - xm * 256, ya - ym * 256
    x, y = x + xm, y + ym
    for i = 1, #tanks do
      local t = tanks[i]
      if t.player_num ~= owner then
        local dx, dy = t.wx - x, t.wy - y
        if math.abs(dx) < 112 and math.abs(dy) < 112 and dx * dx + dy * dy < 112 * 112 then
          out[#out + 1] = { mx = math.floor(x / 256), my = math.floor(y / 256), hit_type = 1, hit_id = t.player_num }
          return out
        end
      end
    end
    mx, my = math.floor(x / 256), math.floor(y / 256)
    if mx ~= lx or my ~= ly then
      out[#out + 1] = { mx = mx, my = my, hit_type = 0, hit_id = 0 }; lx, ly = mx, my
    end
  end
  return out
end


local C      = require("constants")
local cpf    = require("cpathfinder")
local danger = require("danger")
local B      = require("builder")
local BP     = require("builder_pool")
local V2     = require("base_shield_v2")
local U      = require("util")

local SQ = require("squad")
SQ.blitz_window = function() return nil end
SQ.blitz_shot_lines = function() return nil end
local FV = require("focus_vote")
FV.may_place = function() return true end
FV.note_reserve = function() end
local PILLSQ = {}
-- A bare true marks a live pill (fast_setup's solid test reads a pill table).
require("pill_cover").pill_on_square = function(_, mx, my)
  local p = PILLSQ[my * 256 + mx]
  if p == true then return { mx = mx, my = my, health = 15 } end
  return p
end
cpf.influence_at = function() return 1 end
danger.tank_fire_age = function() return nil, nil end
danger.lgm_path_safe_enhanced = function() return true end
danger.lgm_certain_death = function() return nil end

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
local function count_log(pat)
  local n = 0
  for i = 1, #LOG do if LOG[i]:find(pat) then n = n + 1 end end
  return n
end

local TX, TY = 102, 131
local function mk(pills, opts)
  opts = opts or {}
  local info = { tankx = TX * 256 + 128, tanky = TY * 256 + 128,
                 man_status = C.LGM_INTANK, inboat = false,
                 trees = opts.trees or 8, carried_pills = 0, speed = 0,
                 direction = 0, mines = 0, shells = 25, armour = 10,
                 player_number = 1, objects = {}, base = { x = TX, y = TY } }
  local goal = { kind = opts.kind or "refuel_at_base", mx = TX, my = TY, target_id = 12 }
  local pt = {}
  for i, p in ipairs(pills) do
    local pill = { mx = p[1], my = p[2], anger = p.anger or 0, owner = "hostile", health = 15 }
    pt[#pt + 1] = { pill = pill, id = 14 + i, dist = math.abs(p[1] - TX) + math.abs(p[2] - TY),
                    anger = pill.anger }
  end
  local state = { tick = 2197, goal = goal,
                  builder = { mode = "opportunistic", need_trees = 0 },
                  pf = { next_mx = -1, next_my = -1, status = "idle" },
                  perc = { threat_at_tank = 0, enemy_tanks = {}, pill_threats = pt } }
  local b12 = { mx = TX, my = TY, owner = "friendly" }
  local world = { pills = {}, bases = { [12] = b12 }, pill_at = {},
                  base_at = { [TY * 256 + TX] = { id = 12, base = b12 } } }
  return state, world, info, goal
end
local function reset()
  for k in pairs(TER) do TER[k] = nil end
  for k in pairs(PILLSQ) do PILLSQ[k] = nil end
  for i = #LOG, 1, -1 do LOG[i] = nil end
  C.BASE_SHIELD_ANY_GOAL = true
  C.BASE_SHIELD_CLOSE_PILL = true
  C.BASE_SHIELD_CLOSE_PARK = true
  C.BASE_SHIELD_SUSTAIN = false
  C.BASE_SHIELD_V2_PLAN = true
  C.BASE_SHIELD_V2_SCHED = false
  C.BASE_SHIELD_V2_STAY = false
  C.SHOT_SIM_ENGINE_EXACT = true
end
local function decide(st, w, inf)
  local saved = BP.rung
  BP.rung = function() return nil end
  local c = B.decide(st, w, inf, st.tick)
  BP.rung = saved
  return c
end
local function sq(w) return w and string.format("(%d,%d)", w.mx, w.my) or "nil" end
-- park point and its in-grid neighbours all covered (pk.cov bits)
local function nine_covered(pk)
  for dj = -1, 1 do
    for di = -1, 1 do
      local i, j = pk.i + di, pk.j + dj
      if i >= 0 and i <= 4 and j >= 0 and j <= 4
         and bit.band(pk.cov, bit.lshift(1, j * 5 + i)) == 0 then return false end
    end
  end
  return true
end
local function plan(pmx, pmy, others)
  local st, w = mk({ { pmx, pmy } })
  return V2.plan(st, w, { mx = pmx, my = pmy }, TX, TY, others)
end

print("1. knobs")
for _, k in ipairs({ "BASE_SHIELD_V2_PLAN", "BASE_SHIELD_V2_SCHED", "BASE_SHIELD_V2_STAY",
                     "WSIM_PILL_COOLDOWN_STEP" }) do
  check(k .. " default true", C[k] == true)
  check(k .. " PRESETS.keel false", C.PRESETS.keel[k] == false)
  check(k .. " PRESETS.mast false", C.PRESETS.mast[k] == false)
  local found = false
  for _, n in ipairs(require("pool_render").C_NAMES) do if n == k then found = true end end
  check(k .. " in C_NAMES", found)
end
do
  local names = require("pool_render").C_NAMES
  local sorted = true
  for i = 2, #names do if names[i - 1] > names[i] then sorted = false end end
  check("C_NAMES still sorted", sorted)
end

print("2. A: range inclusive")
check("dx=2048 in range", V2.in_range(0, 0, 128 + 2048, 128, 2048))
check("dx=2049 out of range", not V2.in_range(0, 0, 128 + 2049, 128, 2048))
check("1229^2+1638^2 (2047.8) in", V2.in_range(0, 0, 128 + 1229, 128 + 1638, 2048))
check("1230^2+1639^2 (2049.2) out", not V2.in_range(0, 0, 128 + 1230, 128 + 1639, 2048))
do
  -- pill (94,131): 8 tiles W. Grid x = 102.15..102.85, pill centre 94.5:
  -- dx = 7.65..8.35 tiles = 1958..2138 wu. Points with dx <= 2048 are in.
  reset()
  local st, w = mk({ { 94, 131 } })
  local r = V2.rays(st, 94, 131, TX, TY)
  local n_out = 0
  for k = 1, 25 do if r[k].out then n_out = n_out + 1 end end
  -- dx (wu) i = 0..4: 1958, 2003, 2048, 2093, 2138. dy (wu) j = 0..4:
  -- -90, -45, 0, 45, 90. Column i = 2 is in only on j = 2 (2048 exactly);
  -- sqrt(2048^2 + 45^2) = 2048.5 is out. Out: 10 (i = 3, 4) + 4 = 14.
  check("pill 8 W: 14 points out", n_out == 14, n_out)
  check("pill 8 W: (2,2) dx=2048 exactly is in", not r[13].out, tostring(r[13].out))
  check("pill 8 W: (3,2) dx=2093 is out", r[14].out == true)
  local walls, pk = V2.plan(st, w, { mx = 94, my = 131 }, TX, TY)
  -- No grid point has all 8 neighbours out of range (a neighbour off the
  -- grid counts as open), so the plan takes a wall with full margin.
  check("pill 8 W: a plan with at most one wall", walls and #walls <= 1, walls and #walls)
  check("pill 8 W: park with 8 free neighbours", pk and pk.margin == 8, pk and pk.margin)
end

print("3. the corner case: pad (102,131), pill (101,132)")
reset()
do
  local walls, pk = plan(101, 132)
  check("plan found", walls ~= nil)
  check("one wall", walls and #walls == 1, walls and #walls)
  -- The shells to (2,2), (3,1), (4,0), (1,3), (0,4), (0,3), (1,4) enter the
  -- pad from the pill square itself: no ring wall stops them. Wall W
  -- (101,131) covers rows 0-2 west; wall S (102,132) covers rows 2-4 east.
  -- Park (1,1) with W or (3,3) with S: 7 of 8 neighbours, only (2,2) open.
  -- Both tie on every rule; scan order takes (1,1). (3,3)+S is the old
  -- CLOSE_PARK answer.
  -- C.BSV2_PARK_BODY_FIT: the tank's body (radius 112 wu) cannot reach
  -- (1,1) or (3,3), 83 wu from the wall. The wall stays W; the park moves
  -- to (2,1), 128 wu from it, margin 5 (test_bsv2_park_body_fit.lua).
  local pair = walls and walls[1] and (sq(walls[1]) .. "@" .. pk.i .. "," .. pk.j)
  if C.BSV2_PARK_BODY_FIT then
    check("body fit: wall W + park (2,1)", pair == "(101,131)@2,1", pair)
    check("body fit: margin 5 of 8", pk and pk.margin == 5, pk and pk.margin)
  else
    check("wall W + park (1,1), or wall S + park (3,3)",
          pair == "(101,131)@1,1" or pair == "(102,132)@3,3", pair)
    check("margin 7 of 8 (the best here: the centre shell has no ring square)",
          pk and pk.margin == 7, pk and pk.margin)
  end
  check("park point itself covered", pk and bit.band(pk.cov, bit.lshift(1, pk.j * 5 + pk.i)) ~= 0)
  print(string.format("     corner case: park grid (%d,%d), covered %d/25, margin %d/8",
    pk.i, pk.j, pk.ncov, pk.margin))
end

print("4. every pill offset in range, open grass")
do
  reset()
  local full, part, none, nones, parts = 0, 0, 0, {}, {}
  local free = 0
  for dy = -8, 8 do
    for dx = -8, 8 do
      if not (dx == 0 and dy == 0) then
        -- the pill reaches some pad point: centre distance to the pad <= range
        local px, py = TX + dx, TY + dy
        local st, w = mk({ { px, py } })
        PILLSQ[py * 256 + px] = true
        local walls, pk = V2.plan(st, w, { mx = px, my = py }, TX, TY)
        PILLSQ[py * 256 + px] = nil
        if pk and pk.free then free = free + 1
        elseif not walls then none = none + 1; nones[#nones + 1] = string.format("(%+d,%+d)", dx, dy)
        elseif pk.margin == 8 then full = full + 1
        else part = part + 1; parts[#parts + 1] = string.format("(%+d,%+d)m%d", dx, dy, pk.margin) end
        if walls then
          check(string.format("(%+d,%+d): at most one wall, a pad neighbour", dx, dy),
            #walls <= 1 and (#walls == 0 or math.max(math.abs(walls[1].mx - TX), math.abs(walls[1].my - TY)) == 1),
            #walls)
        end
      end
    end
  end
  print(string.format("     TABLE offsets with a shell on some pad point: full margin %d, part margin %d, none %d (free %d)",
    full, part, none, free))
  print("     none: " .. table.concat(nones, " "))
  print("     part: " .. table.concat(parts, " "))
  local touching = true
  for _, s in ipairs(nones) do
    local dx, dy = s:match("%(([%+%-]%d+),([%+%-]%d+)%)")
    dx, dy = tonumber(dx), tonumber(dy)
    if math.max(math.abs(dx), math.abs(dy)) ~= 1 then touching = false end
  end
  check("every 'none' offset is a pill on a pad neighbour square", touching)
  check("'none' = the 4 side squares", #nones == 4, #nones)
  if C.BSV2_PARK_BODY_FIT then
    -- C.BSV2_PARK_BODY_FIT: a full-margin point next to the wall is one the
    -- tank's body cannot reach. The 4 corner squares drop to margin 5 (park
    -- (2,1) style, 128 wu off the wall); 24 far diagonal pills drop to 7.
    local m5, m7 = 0, 0
    for _, s in ipairs(parts) do
      if s:match("m5$") then m5 = m5 + 1 elseif s:match("m7$") then m7 = m7 + 1 end
    end
    check("body fit: 'part' = 4 corners at margin 5 + 24 at margin 7",
          #parts == 28 and m5 == 4 and m7 == 24, #parts .. " m5=" .. m5 .. " m7=" .. m7)
  else
    check("'part' = the 4 corner squares, margin 7", #parts == 4, #parts)
  end
end

print("5/6. reuse a standing ring wall")
reset()
do
  TER[132 * 256 + 102] = C.T_BUILDING
  local walls, pk = plan(101, 132)
  check("standing (102,132): no new wall", walls and #walls == 0, walls and #walls)
  check("wsq lists (102,132)", pk and pk.wsq[1] and sq(pk.wsq[1]) == "(102,132)", pk and #pk.wsq)
  check("not out (a wall is counted)", pk and not pk.out)
  TER[132 * 256 + 102] = C.T_HALFBUILD
  walls = plan(101, 132)
  check("half wall (102,132): reused", walls and #walls == 0, walls and #walls)
end

print("7. no wall on river, boat, deep sea, mine, base, pill")
for _, case in ipairs({
    { "river", C.T_RIVER }, { "boat", C.T_BOAT }, { "deep sea", C.T_DEEPSEA },
    { "mine", GRASS + _G.TERRAIN_MINE_FLAG }, { "swamp", C.T_SWAMP } }) do
  reset()
  TER[132 * 256 + 102] = case[2]
  local walls = plan(101, 132)
  check(case[1] .. " on (102,132): not the wall", not walls or #walls == 0
        or sq(walls[1]) ~= "(102,132)", walls and walls[1] and sq(walls[1]))
end
reset()
do
  local st, w = mk({ { 101, 132 } })
  local b2 = { mx = 102, my = 132, owner = "friendly" }
  w.base_at[132 * 256 + 102] = { id = 13, base = b2 }
  local walls = V2.plan(st, w, { mx = 101, my = 132 }, TX, TY)
  check("base on (102,132): not the wall", not walls or #walls == 0 or sq(walls[1]) ~= "(102,132)",
        walls and walls[1] and sq(walls[1]))
  PILLSQ[132 * 256 + 102] = true
  st._bsv2_plans = nil
  walls = V2.plan(st, w, { mx = 101, my = 132 }, TX, TY)
  check("pill on (102,132): not the wall", not walls or #walls == 0 or sq(walls[1]) ~= "(102,132)",
        walls and walls[1] and sq(walls[1]))
  check("square_class: boat nil", (function() TER[1] = C.T_BOAT; local c = V2.square_class(w, 1, 0); TER[1] = nil; return c == nil end)())
end

print("8. forest is weak cover")
reset()
do
  -- pill (99,131) straight W, dist 3: the ray enters the pad through (101,131).
  local walls, pk = plan(99, 131)
  local w0 = walls and walls[1] and sq(walls[1])
  check("grass: a wall", w0 ~= nil, w0)
  TER[walls[1].my * 256 + walls[1].mx] = C.T_FOREST
  local walls2, pk2 = plan(99, 131)
  local w2 = walls2 and walls2[1] and sq(walls2[1])
  print("     straight W 3: grass wall " .. tostring(w0) .. ", with it forest: " .. tostring(w2)
        .. (pk2 and pk2.forest and " (forest)" or ""))
  check("forest on the best square: grass elsewhere if it covers, else forest flagged",
        w2 ~= nil and (w2 ~= w0 or (pk2 and pk2.forest)), w2)
  -- every ring square forest: the wall is forest, flagged
  reset()
  for dy = -1, 1 do for dx = -1, 1 do
    if dx ~= 0 or dy ~= 0 then TER[(TY + dy) * 256 + TX + dx] = C.T_FOREST end
  end end
  TER[131 * 256 + 103] = GRASS   -- the exit east
  local walls3, pk3 = plan(101, 132)
  check("all forest ring: the wall is forest, pk.forest", walls3 and #walls3 == 1 and pk3.forest,
        walls3 and #walls3)
end

print("9. the wall keeps the tank a way off the pad")
reset()
do
  -- deep sea on every side but W; the plan must not wall W (101,131)
  TER[131 * 256 + 103] = C.T_DEEPSEA
  TER[130 * 256 + 102] = C.T_DEEPSEA
  TER[132 * 256 + 102] = C.T_DEEPSEA
  local walls = plan(99, 131)
  check("only exit W: no wall on (101,131)", not walls or #walls == 0 or sq(walls[1]) ~= "(101,131)",
        walls and walls[1] and sq(walls[1]))
end

print("10. not on another hostile pill's ray")
reset()
do
  -- main pill (101,133) S-W; other pill (99,131) W. Report the pick with and
  -- without the other pill; with it, the wall avoids the other ray if a
  -- full-margin choice exists off it.
  local w1 = plan(101, 133)
  local w2, pk2 = plan(101, 133, { { mx = 101, my = 133 }, { mx = 99, my = 131 } })
  print("     main (101,133): alone " .. sq(w1 and w1[1]) .. ", with other (99,131): " .. sq(w2 and w2[1]))
  local st, w = mk({ { 99, 131 } })
  local orr = V2.rays(st, 99, 131, TX, TY)
  local on = false
  if w2 and w2[1] then
    for k = 1, 25 do
      for _, s in ipairs(orr[k].sq or {}) do
        if s == w2[1].my * 256 + w2[1].mx then on = true end
      end
    end
  end
  check("with the other pill: wall off its ray (or none fits)", not on or (w1 and w2 and sq(w1[1]) == sq(w2[1])), sq(w2 and w2[1]))
end

print("11. exact sim only; keyed caches; keyed skip log")
reset()
do
  C.SHOT_SIM_ENGINE_EXACT = false
  check("SHOT_SIM_ENGINE_EXACT false: no plan", plan(101, 132) == nil)
  C.SHOT_SIM_ENGINE_EXACT = true
  local st, w = mk({ { 101, 132 }, { 99, 131 } })
  V2.plan(st, w, { mx = 101, my = 132 }, TX, TY)
  V2.plan(st, w, { mx = 99, my = 131 }, TX, TY)
  local n0 = SIM_CALLS
  for _ = 1, 3 do
    V2.plan(st, w, { mx = 101, my = 132 }, TX, TY)
    V2.plan(st, w, { mx = 99, my = 131 }, TX, TY)
  end
  check("two pills alternating: no new shell walks (keyed ray cache)", SIM_CALLS == n0, SIM_CALLS - n0)
  TER[132 * 256 + 102] = C.T_BUILDING
  local walls = V2.plan(st, w, { mx = 101, my = 132 }, TX, TY)
  check("terrain change: plan redone (reuses the new wall)", walls and #walls == 0, walls and #walls)
  check("terrain change: still no new shell walk", SIM_CALLS == n0, SIM_CALLS - n0)
  -- skip log once per pad+pill, two pills
  for i = #LOG, 1, -1 do LOG[i] = nil end
  for _ = 1, 3 do
    V2.skip_log(st, TX, TY, { pill = { mx = 101, my = 131 }, dist = 1 })
    V2.skip_log(st, TX, TY, { pill = { mx = 102, my = 130 }, dist = 1 })
  end
  if not IN_OPT then
    check("skip log: one line per pad and pill", count_log("BASE_SHIELD_V2_SKIP") == 2, count_log("BASE_SHIELD_V2_SKIP"))
  end
end

print("12. base_shield_pick: any distance and anger")
for _, case in ipairs({ { 99, 131, 0.30, "anger 0.30 exactly, dist 3 (item 5)" },
                        { 98, 133, 1.0, "angry dist 6 (far rule, item 2)" },
                        { 101, 132, 0, "calm corner dist 2" },
                        { 103, 129, 0.5, "dist 3 diagonal" } }) do
  reset()
  local st, w = mk({ { case[1], case[2], anger = case[3] } })
  local pill, _, wx, wy, walls, park = B.base_shield_pick(st, TX, TY, w)
  check(case[4] .. ": v2 plan", pill and park and park.v2, pill and park and tostring(park.v2))
  check(case[4] .. ": one wall next to the pad", walls and #walls == 1
        and math.max(math.abs(walls[1].mx - TX), math.abs(walls[1].my - TY)) == 1, walls and #walls)
end
reset()
do
  -- a pill 9 tiles away: no grid point in range: nothing to shield
  local st, w = mk({ { 93, 131 } })
  local pill = B.base_shield_pick(st, TX, TY, w)
  check("pill 9 W (no point in range): no shield", pill == nil, pill and pill.mx)
  -- two pills: the nearer one with a plan wins
  st, w = mk({ { 98, 131 }, { 101, 132 } })
  pill = B.base_shield_pick(st, TX, TY, w)
  check("two pills: the nearer (101,132)", pill and pill.mx == 101 and pill.my == 132, pill and pill.mx)
  C.BASE_SHIELD_V2_PLAN = false
  st, w = mk({ { 101, 132 } })
  local _, _, _, _, _, park = B.base_shield_pick(st, TX, TY, w)
  check("V2_PLAN off: the old plan (no v2 flag)", not (park and park.v2))
end

print("13. park through dispatch; cover forest; T_BOAT")
reset()
do
  local st, w, inf, goal = mk({ { 101, 132, anger = 1 } })
  B.set_mode(st, w, inf, goal)
  local wt0 = st.builder.wall_target and sq(st.builder.wall_target)
  check("set_mode: base_shield, wall (101,131) or (102,132)", st.builder.mode == "base_shield"
        and (wt0 == "(101,131)" or wt0 == "(102,132)"), tostring(st.builder.mode) .. " " .. tostring(wt0))
  check("park set", goal._bsc_park and goal._bsc_park.v2)
  -- the builder is out: trees 0, the goals.lua shield puts mode base_shield
  inf.trees = 0
  inf.man_status = C.LGM_MOVING
  local orig = B.base_shield_pick
  st.builder.mode = "base_shield"
  goal._bsc_park = nil
  -- call the any-goal step again through set_mode with the mode forced
  local gm = goal.shield_wall_mx
  B.set_mode(st, w, inf, goal)
  check("trees 0, builder out: park kept", goal._bsc_park and goal._bsc_park.v2,
        tostring(goal._bsc_park))
  B.base_shield_pick = orig
  -- trees short, no forest: v2 parks anyway
  reset()
  st, w, inf, goal = mk({ { 101, 132, anger = 1 } }, { trees = 0 })
  B.set_mode(st, w, inf, goal)
  check("trees 0 at the start: park set (v2)", goal._bsc_park and goal._bsc_park.v2)
  -- cover forest protection
  reset()
  for dy = -1, 1 do for dx = -1, 1 do
    if dx ~= 0 or dy ~= 0 then TER[(TY + dy) * 256 + TX + dx] = C.T_FOREST end
  end end
  TER[131 * 256 + 103] = GRASS
  st, w, inf, goal = mk({ { 101, 132, anger = 1 } })
  B.set_mode(st, w, inf, goal)
  local prot = st._bsv2_protect
  local pk = goal._bsc_park
  check("forest plan: protect set", prot and pk and next(prot) ~= nil)
  local k = next(prot)
  local fx, fy = k % 256, math.floor(k / 256)
  local saved = B._decide_inner
  B._decide_inner = function() return { x = fx, y = fy, action = BUILDMODE_FARM } end
  local c = B.decide(st, w, inf, st.tick)
  check("FARM on the cover forest: refused", c == nil, c and c.action)
  if not IN_OPT then check("refusal logged", count_log("BASE_SHIELD_V2 reject") >= 1) end
  B._decide_inner = function() st._bsv2_clear_ok = k; return { x = fx, y = fy, action = BUILDMODE_FARM } end
  c = B.decide(st, w, inf, st.tick)
  check("the schedule's own clear order: allowed", c and c.action == BUILDMODE_FARM)
  check("clear_ok used once", st._bsv2_clear_ok == nil)
  B._decide_inner = function() return { x = fx + 5, y = fy, action = BUILDMODE_FARM } end
  c = B.decide(st, w, inf, st.tick)
  check("FARM elsewhere: allowed", c and c.action == BUILDMODE_FARM)
  B._decide_inner = saved
  C.BASE_SHIELD_V2_PLAN = false
  B._decide_inner = function() return { x = fx, y = fy, action = BUILDMODE_FARM } end
  c = B.decide(st, w, inf, st.tick)
  check("V2_PLAN off: no protection", c and c.action == BUILDMODE_FARM)
  B._decide_inner = saved
end

print("14. steering parks on the v2 point with CLOSE_PARK off")
reset()
do
  local S = require("steering")
  local st, w, inf, goal = mk({ { 101, 132, anger = 1 } })
  B.set_mode(st, w, inf, goal)
  local P = goal._bsc_park
  C.BASE_SHIELD_CLOSE_PARK = false
  local x, y = S.refuel_park_target(st, w, inf, goal)
  check("drive to the v2 point", x == P.wx and y == P.wy, x)
  inf.tankx, inf.tanky = P.wx, P.wy
  x = S.refuel_park_target(st, w, inf, goal)
  check("on the point: brake (nil)", x == nil, x)
  C.BASE_SHIELD_V2_PLAN = false
  goal._bsc_arrived = nil
  inf.tankx, inf.tanky = TX * 256 + 128, TY * 256 + 128
  x = S.refuel_park_target(st, w, inf, goal)
  check("both knobs off: no v2 park override", x ~= P.wx or y ~= P.wy, x)
end

print("15. C.BSV2_PLAN_APPROACH_COVER: the wall also covers the drive in")
-- bsv2_shield_a_corner: pad (102,131), pill (101,132). Wall (102,132) (east
-- of the pill) is on the shell lines to the drive in from the east along
-- y=131; wall (101,131) (north of the pill) on those from the north.
reset()
do
  local function plan_from(tx, ty, st0)
    local st, w = mk({ { 101, 132 } })
    if st0 then st = st0 end
    if tx then
      st._last_info = { tankx = tx * 256 + 128, tanky = ty * 256 + 128 }
    else
      st._last_info = nil
    end
    local walls, pk = V2.plan(st, w, { mx = 101, my = 132 }, TX, TY)
    return walls and walls[1] and sq(walls[1]) or "nil", pk, st
  end
  check("knob default true", C.BSV2_PLAN_APPROACH_COVER == true)
  check("PRESETS.keel false", C.PRESETS.keel.BSV2_PLAN_APPROACH_COVER == false)
  check("PRESETS.mast false", C.PRESETS.mast.BSV2_PLAN_APPROACH_COVER == false)
  local found = false
  for _, n in ipairs(require("pool_render").C_NAMES) do if n == "BSV2_PLAN_APPROACH_COVER" then found = true end end
  check("in C_NAMES", found)
  local off_pick = (function()
    C.BSV2_PLAN_APPROACH_COVER = false
    local w1 = plan_from(112, 134)
    C.BSV2_PLAN_APPROACH_COVER = true
    return w1
  end)()
  check("knob off: today's pick (101,131)", off_pick == "(101,131)", off_pick)
  local we, pke = plan_from(112, 134)
  check("tank east (112,134): wall (102,132)", we == "(102,132)", we)
  check("tank east: approach squares covered > 0", pke and (pke.appr or 0) > 0, pke and pke.appr)
  local wn, pkn = plan_from(102, 121)
  check("tank north (102,121): wall (101,131)", wn == "(101,131)", wn)
  check("tank north: approach squares covered > 0", pkn and (pkn.appr or 0) > 0, pkn and pkn.appr)
  -- on the pad: the side it came from is kept (no flip on arrival)
  local _, _, st2 = plan_from(112, 134)
  local wpad = plan_from(102, 131, st2)
  check("on the pad after coming from the east: still (102,132)", wpad == "(102,132)", wpad)
  -- the goal pick's short copy of info (goals.lua: tmx, tmy only)
  local stc = mk({ { 101, 132 } })
  stc._last_info = { tmx = 112, tmy = 134 }
  local wc = V2.plan(stc, select(2, mk({ { 101, 132 } })), { mx = 101, my = 132 }, TX, TY)
  check("goal-pick info copy (tmx,tmy), tank east: wall (102,132)", wc and wc[1] and sq(wc[1]) == "(102,132)", wc and wc[1] and sq(wc[1]))
  local wnone = plan_from(nil)
  check("no tank info: today's pick (101,131)", wnone == "(101,131)", wnone)
  local wfresh = plan_from(102, 131)
  check("on the pad, side unknown: today's pick (101,131)", wfresh == "(101,131)", wfresh)
  -- the cache: one pad, two sides, two plans
  local _, _, st3 = plan_from(112, 134)
  local w3 = plan_from(102, 121, st3)
  check("cache: side change re-plans (east then north)", w3 == "(101,131)", w3)
  -- a standing wall is still reused (no new wall), whatever the side
  TER[131 * 256 + 101] = C.T_BUILDING
  local ws = plan_from(112, 134)
  check("standing wall (101,131), tank east: no new wall", ws == "nil", ws)
  TER[131 * 256 + 101] = nil
end

print(string.format("%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
