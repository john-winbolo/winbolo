-- =========================================================================
-- test_builder_forward_bias.lua -- standalone unit tests (Andrew, 2026-12-07)
-- for C.BUILDER_FORWARD_BIAS (builder_pool.lua: M.travel_dir,
-- M.farm_fwd_factor, M.slow_build_pick / M.slow_build_tile, the farm row's
-- tripcost x fwd in M.score_row; init.lua state.slow_build).
--   0. knobs: on by default, off in KEEL and MAST; values; C_NAMES.
--   1. travel_dir from the route (3 tiles ahead), from the heading with no
--      route, nil when stopped; info.speed only with no recent sample.
--   2. farm factor 0.7 / 1.0 / 1.5 by angle; score_row tripcost x fwd and
--      the fwd{} chip; knob off = no fwd, the old tripcost.
--   3. slow_build: a tile ahead when the man beats the tank AND it is a
--      time gain over the own-tile road to the same point (review round 2), the own
--      tile when not, and with no route; a tile builder.lua would refuse
--      (enemy keep-out / trip limit) is not picked; knob off = own tile;
--      one SLOW_BUILD_FWD line per change.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_builder_forward_bias.lua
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
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, ...) return cap(...) end })
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.OBJECT_TANK, _G.OBJECT_SHOT = _G.OBJECT_TANK or 0, _G.OBJECT_SHOT or 1
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 1
_G.KIND_NORMAL = 0
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end

-- Terrain: grass everywhere unless TER names the tile.
local TER = {}
_G.get_terrain = function(mx, my) return TER[my * 256 + mx] or 7 end

local C      = require("constants")
local threat = require("threat")
local BP     = require("builder_pool")
threat.at = function() return 0 end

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
local function near(a, b, eps)
  return type(a) == "number" and type(b) == "number" and math.abs(a - b) <= (eps or 0.01)
end
local function logged(pat)
  for _, s in ipairs(LOG) do if s:find(pat) then return s end end
  return nil
end

local function info_at(mx, my, opt)
  opt = opt or {}
  return { tankx = opt.wx or (mx * 256 + 128), tanky = opt.wy or (my * 256 + 128),
           tank_angle = opt.angle, direction = opt.angle, speed = opt.speed or 0,
           carried_pills = 0, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, shells = 40, trees = opt.trees or 40, mines = 0,
           player_number = 0 }
end
local function route(pts)
  local chain = {}
  for _, p in ipairs(pts) do chain[#chain + 1] = p[1]; chain[#chain + 1] = p[2] end
  return { status = "done", next_mx = pts[2] and pts[2][1] or -1,
           next_my = pts[2] and pts[2][2] or -1, path_chain = chain }
end
local function east_route()
  local pts = {}
  for x = 100, 110 do pts[#pts + 1] = { x, 100 } end
  return route(pts)
end

-- ── 0. knobs ────────────────────────────────────────────────────────────
print("knobs")
check("BUILDER_FORWARD_BIAS default true (HELM)", C.BUILDER_FORWARD_BIAS == true)
check("BUILDER_FORWARD_PATH_TILES 3", C.BUILDER_FORWARD_PATH_TILES == 3)
check("BUILDER_FORWARD_FARM_AHEAD 0.7", C.BUILDER_FORWARD_FARM_AHEAD == 0.7)
check("BUILDER_FORWARD_FARM_BEHIND 1.5", C.BUILDER_FORWARD_FARM_BEHIND == 1.5)
check("keel: BUILDER_FORWARD_BIAS false", C.PRESETS.keel.BUILDER_FORWARD_BIAS == false)
check("mast: BUILDER_FORWARD_BIAS false", C.PRESETS.mast.BUILDER_FORWARD_BIAS == false)
do
  local names = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do names[n] = true end
  for _, n in ipairs({ "BUILDER_FORWARD_BIAS", "BUILDER_FORWARD_PATH_TILES",
                       "BUILDER_FORWARD_FARM_AHEAD", "BUILDER_FORWARD_FARM_BEHIND" }) do
    check("C_NAMES has " .. n, names[n] == true)
  end
end

-- ── 1. travel direction ─────────────────────────────────────────────────
print("travel_dir")
do
  -- Route east from (100,100): the point 3 tiles ahead is (103,100).
  local st = { tick = 500, pf = east_route() }
  local dx, dy, src = BP.travel_dir(st, info_at(100, 100), 500)
  check("route: src route", src == "route", src)
  check("route: east (1,0)", near(dx, 1) and near(dy, 0), tostring(dx) .. "," .. tostring(dy))
  check("route: point 3 tiles ahead (103,100)", st._bfwd.px == 103 and st._bfwd.py == 100,
        tostring(st._bfwd.px) .. "," .. tostring(st._bfwd.py))
  -- A short route (2 tiles) aims at its end.
  local st2 = { tick = 500, pf = route({ { 100, 100 }, { 100, 101 }, { 100, 102 } }) }
  local ex, ey, es = BP.travel_dir(st2, info_at(100, 100), 500)
  check("short route: aims at the end (south)", es == "route" and near(ex, 0) and near(ey, 1),
        tostring(ex) .. "," .. tostring(ey))
  -- A new chain on the same tick is re-read (memo keyed on the chain).
  st.pf = route({ { 100, 100 }, { 99, 100 }, { 98, 100 }, { 97, 100 } })
  local wx = BP.travel_dir(st, info_at(100, 100), 500)
  check("same tick, new chain: west", near(wx, -1), wx)

  -- No route, moved in the last 8 ticks: heading. Angle 64 = east.
  local sh = { tick = 600 }
  BP.fwd_note(sh, info_at(100, 100), 596)
  local hx, hy, hs = BP.travel_dir(sh, info_at(100, 100, { wx = 100 * 256 + 160, angle = 64 }), 600)
  check("heading: src heading", hs == "heading", hs)
  check("heading 64: east (1,0)", near(hx, 1) and near(hy, 0), tostring(hx) .. "," .. tostring(hy))
  local sh2 = { tick = 600 }
  BP.fwd_note(sh2, info_at(100, 100), 597)
  local nx, ny = BP.travel_dir(sh2, info_at(100, 100, { wy = 100 * 256 + 100, angle = 0 }), 600)
  check("heading 0: north (0,-1)", near(nx, 0) and near(ny, -1), tostring(nx) .. "," .. tostring(ny))

  -- Stopped: same position in the window -> nil, even with a stale speed.
  local ss = { tick = 700 }
  BP.fwd_note(ss, info_at(100, 100), 695)
  BP.fwd_note(ss, info_at(100, 100), 699)
  local sx, _, s_src = BP.travel_dir(ss, info_at(100, 100, { angle = 64, speed = 12 }), 700)
  check("stopped (no move in 8 ticks): nil", sx == nil and s_src == "none", s_src)
  -- An old sample (> 8 ticks) does not count; no recent sample: speed decides.
  local so = { tick = 800 }
  BP.fwd_note(so, info_at(90, 90), 780)
  local ox = BP.travel_dir(so, info_at(100, 100, { angle = 64, speed = 0 }), 800)
  check("no recent sample, speed 0: nil", ox == nil, ox)
  so._bfwd = nil
  local ox2, _, os2 = BP.travel_dir(so, info_at(100, 100, { angle = 64, speed = 8 }), 801)
  check("no recent sample, speed 8: heading", os2 == "heading" and near(ox2, 1), os2)
end

-- ── 2. farm factor ──────────────────────────────────────────────────────
print("farm factor")
do
  local function fac(fx, fy)
    local st = { tick = 500, pf = east_route() }
    return BP.farm_fwd_factor(st, info_at(100, 100), 500, fx, fy)
  end
  local f, deg = fac(104, 100)
  check("ahead (0 deg): 0.7", f == 0.7 and near(deg, 0), f)
  check("ahead (45 deg, (104,104)): 0.7", fac(104, 104) == 0.7, fac(104, 104))
  check("side (63 deg, (102,104)): 1.0", fac(102, 104) == 1.0, fac(102, 104))
  check("side (90 deg, (100,104)): 1.0", fac(100, 104) == 1.0, fac(100, 104))
  check("side (135 deg, (96,104)): 1.0", fac(96, 104) == 1.0, fac(96, 104))
  local fb, db = fac(96, 100)
  check("behind (180 deg): 1.5", fb == 1.5 and near(db, 180), fb)
  check("behind (153 deg, (96,102)): 1.5", fac(96, 102) == 1.5, fac(96, 102))
  local st = { tick = 500 }
  check("no direction: 1.0", BP.farm_fwd_factor(st, info_at(100, 100), 500, 104, 100) == 1.0)

  -- score_row on a farm row: tripcost = TRIP_W x trip x fwd.
  local saved_trip = BP.lgm_trip
  BP.lgm_trip = function() return 40, 100, nil end
  local function farm_row(fx, fy)
    return { type = "farm", id = -(fy * 256 + fx), mx = fx, my = fy, dist = 4,
             leash = 8, wedge = "E", trees_need = 0 }
  end
  local function scored(fx, fy)
    local st = { tick = 500, pf = east_route(), perc = { enemy_tanks = {} } }
    local r = farm_row(fx, fy)
    BP.score_row(st, { pills = {}, bases = {} }, info_at(100, 100, { trees = 5 }), 500, r,
                 { ok = true, reserve = 0 })
    return r
  end
  local tw = C.BUILDER_POOL_TRIP_W
  local ra = scored(104, 100)
  check("score_row ahead: fwd 0.7", ra.fwd == 0.7, ra.fwd)
  check("score_row ahead: c_trip = trip_w x 100 x 0.7", near(ra.c_trip, tw * 100 * 0.7), ra.c_trip)
  local rb = scored(96, 100)
  check("score_row behind: c_trip = trip_w x 100 x 1.5", near(rb.c_trip, tw * 100 * 1.5), rb.c_trip)
  local terms = BP.score_terms(ra)
  check("score_terms: x fwd{0.70} = tripcost{}", terms:find("x trip{100t} x fwd{0.70} = tripcost{", 1, true) ~= nil, terms)
  local form = BP.row_formula(ra)
  check("row_formula: fwd segment", form:find("|fwd:angle between", 1, true) ~= nil, form)
  check("row_formula: tripcost x fwd(0.70)", form:find("x trip(100) x fwd(0.70) =", 1, true) ~= nil, form)

  C.BUILDER_FORWARD_BIAS = false
  local ro = scored(104, 100)
  check("knob off: no fwd", ro.fwd == nil, ro.fwd)
  check("knob off: c_trip = trip_w x 100", near(ro.c_trip, tw * 100), ro.c_trip)
  check("knob off: no fwd chip", not BP.score_terms(ro):find("fwd", 1, true))
  C.BUILDER_FORWARD_BIAS = true
  BP.lgm_trip = saved_trip
end

-- ── 2b. forest block: the square further along (M.farm_block_fwd) ───────
-- Andrew's M1 report (s1 trial 2, t=1148): tank (109,126) driving east, no
-- route, 2x2 forest (111..112, 123..124). (111,124) trip 112 was sent;
-- (112,124) trip 144 is further east: 144 x 0.7 = 101 <= 112, so it wins.
print("farm block")
do
  local saved_trip = BP.lgm_trip
  local TRIPS = {}
  -- out = trip / 2: the no-route return leg mirrors the walk out.
  BP.lgm_trip = function(_, _, mx, my) local t = TRIPS[my * 256 + mx]; return t and t / 2, t, nil end
  TER = {}
  for _, p in ipairs({ { 111, 123 }, { 112, 123 }, { 111, 124 }, { 112, 124 } }) do
    TER[p[2] * 256 + p[1]] = C.T_FOREST
  end
  local W = { pills = {}, bases = {} }
  local function setup(trips)
    TRIPS = trips
    local st = { tick = 1148, perc = { enemy_tanks = {} } }
    BP.fwd_note(st, info_at(108, 126), 1144)
    local inf = info_at(109, 126, { wx = 109 * 256 + 8, angle = 64, speed = 12, trees = 8 })
    local row = { type = "farm", id = -(124 * 256 + 111), mx = 111, my = 124, dist = 4,
                  leash = 8, wedge = "N", trees_need = 0 }
    local ctx = { ok = true, reserve = 0 }
    BP.score_row(st, W, inf, 1148, row, ctx)
    return st, inf, row, ctx
  end
  local function K(x, y) return y * 256 + x end
  LOG = {}
  local st, inf, row, ctx = setup({ [K(111, 124)] = 112, [K(112, 124)] = 144,
                                    [K(112, 123)] = 176 })
  check("A: row (111,124) passes, fwd 0.7", not row.reject and row.fwd == 0.7, row.reject or row.fwd)
  local alt = BP.farm_block_fwd(st, W, inf, 1148, row, ctx)
  check("A: picks (112,124)", alt and alt.mx == 112 and alt.my == 124,
        alt and string.format("(%d,%d)", alt.mx, alt.my) or "nil")
  check("A: alt fwd 0.7 x 0.7", alt and near(alt.fwd, 0.49, 1e-9), alt and alt.fwd)
  check("A: alt score >= row score", alt and alt.score >= row.score, alt and alt.score)
  check("A: alt keeps the step-from square", alt and alt.blk_x == 111 and alt.blk_y == 124)
  local ln = logged("^FARM_BLK_FWD t=1148 ")
  if HAS_PRINT2 then
    check("A: FARM_BLK_FWD line, pick (112,124)",
          ln and ln:find("row=(111,124)", 1, true) and ln:find("pick (112,124)", 1, true), ln)
    check("A: (111,123) not asked (not further east)", ln and not ln:find("(111,123)", 1, true), ln)
    check("A: (112,124) out +16 = one grass tile -> ok",
          ln and ln:find("(112,124) along=3.47 out=72/56 trip=144 fwd=0.49 score=28 ok", 1, true), ln)
    check("A: (112,123) further off the line -> blocked=wider",
          ln and ln:find("(112,123) along=3.47 wide=3.00>2.00 blocked=wider", 1, true), ln)
  end
  -- B: the step costs more than the ahead factor gives back: 168 x 0.7 = 118 > 112.
  st, inf, row, ctx = setup({ [K(111, 124)] = 112, [K(112, 124)] = 168, [K(112, 123)] = 200 })
  check("B: too far -> keep the row (nil)", BP.farm_block_fwd(st, W, inf, 1148, row, ctx) == nil)
  -- C: unreachable neighbours -> keep.
  st, inf, row, ctx = setup({ [K(111, 124)] = 112 })
  check("C: unreachable neighbours -> nil", BP.farm_block_fwd(st, W, inf, 1148, row, ctx) == nil)
  -- D: no travel direction -> nil.
  local sd = { tick = 1148, perc = { enemy_tanks = {} } }
  local rd = { type = "farm", id = -1, mx = 111, my = 124, dist = 4, leash = 8, wedge = "N", trees_need = 0 }
  local id = info_at(109, 126, { trees = 8 })
  TRIPS = { [K(111, 124)] = 112, [K(112, 124)] = 144 }
  BP.score_row(sd, W, id, 1148, rd, { ok = true, reserve = 0 })
  check("D: stopped -> nil", BP.farm_block_fwd(sd, W, id, 1148, rd, { ok = true, reserve = 0 }) == nil)
  -- F: S2A s1 trip 2 (t=1978): tank (111,126) east, forest 109..110 x
  -- 128..130, row (109,128) behind the tank. (110,129) and (110,128) are
  -- further east but still behind the tank -> blocked=behind, keep.
  -- (Trips scaled to pass the min score; the check needs no trip.)
  local function blk(tx, ty, trees, rx, ry, trips)
    TER = {}
    for _, p in ipairs(trees) do TER[p[2] * 256 + p[1]] = C.T_FOREST end
    TRIPS = trips
    local s = { tick = 2000, perc = { enemy_tanks = {} } }
    BP.fwd_note(s, info_at(tx - 1, ty), 1996)
    local i = info_at(tx, ty, { wx = tx * 256 + 8, angle = 64, speed = 12, trees = 8 })
    local r = { type = "farm", id = -(ry * 256 + rx), mx = rx, my = ry, dist = 4,
                leash = 8, wedge = "S", trees_need = 0 }
    local c = { ok = true, reserve = 0 }
    BP.score_row(s, W, i, 2000, r, c)
    LOG = {}
    return BP.farm_block_fwd(s, W, i, 2000, r, c), logged("^FARM_BLK_FWD t=2000 "), r
  end
  local clump = function(x0, y0)
    local t = {}
    for y = y0, y0 + 2 do for x = x0, x0 + 1 do t[#t + 1] = { x, y } end end
    return t
  end
  local af, lf = blk(111, 126, clump(109, 128), 109, 128,
                     { [K(109, 128)] = 60, [K(110, 128)] = 68, [K(110, 129)] = 76 })
  check("F: S2A trip 2 -> keep (nil)", af == nil, af and string.format("(%d,%d)", af.mx, af.my))
  if HAS_PRINT2 then
    check("F: (110,128) blocked=behind",
          lf and lf:find("(110,128) along=-0.53 blocked=behind", 1, true), lf)
    check("F: (110,129) blocked=behind",
          lf and lf:find("(110,129) along=-0.53 blocked=behind", 1, true), lf)
  end
  -- G: M2A s1 trip 1 (t=1212): tank (112,126) east, forest 117..118 x
  -- 128..130, row (117,128). Real trips 190 / 254 (out +32); here scaled
  -- to 90 / 154 so the row passes the min score with this mock's value.
  -- The walk to (118,128) goes through (117,128): out +32 > 16 ->
  -- blocked=forest_walk. (118,129) is
  -- further off the line -> blocked=wider. Keep.
  local ag, lg = blk(112, 126, clump(117, 128), 117, 128,
                     { [K(117, 128)] = 90, [K(118, 128)] = 154, [K(118, 129)] = 186 })
  check("G: M2A trip 1 -> keep (nil)", ag == nil, ag and string.format("(%d,%d)", ag.mx, ag.my))
  if HAS_PRINT2 then
    check("G: (118,128) blocked=forest_walk(+32>16)",
          lg and lg:find("(118,128) along=6.47 out=77/45", 1, true)
             and lg:find("blocked=forest_walk(+32>16)", 1, true), lg)
    check("G: (118,129) blocked=wider",
          lg and lg:find("(118,129) along=6.47 wide=3.00>2.00 blocked=wider", 1, true), lg)
    check("G: verdict keep", lg and lg:find("-> keep", 1, true), lg)
  end
  TER = {}
  for _, p in ipairs({ { 111, 123 }, { 112, 123 }, { 111, 124 }, { 112, 124 } }) do
    TER[p[2] * 256 + p[1]] = C.T_FOREST
  end
  -- E: knob off -> score_row ignores blk_x (no fwd at all).
  C.BUILDER_FORWARD_BIAS = false
  st, inf, row, ctx = setup({ [K(112, 124)] = 144 })
  local ro = { type = "farm", id = -1, mx = 112, my = 124, dist = 5, leash = 8, wedge = "N",
               trees_need = 0, blk_x = 111, blk_y = 124 }
  BP.score_row(st, W, inf, 1148, ro, ctx)
  check("E: knob off -> no fwd on a blk row", ro.fwd == nil, ro.fwd)
  C.BUILDER_FORWARD_BIAS = true
  TER = {}
  BP.lgm_trip = saved_trip
end

-- ── 3. slow-terrain road ────────────────────────────────────────────────
print("slow_build")
do
  local SW, RD = C.T_SWAMP, C.T_ROAD
  local function set(x, y, t) TER[y * 256 + x] = t end
  local world = { pills = {} }

  -- A0: swamp, swamp, swamp, the tank at its tile centre. Same horizon
  -- (review round 2, 2026-12-08, slow_build_pick comment): own_len 128,
  -- man_out 0. To the far edge of (102,100):
  --   own   = 20 + 128/16 + 256/3 + 256/3 = 198.67
  --   ahead = 128/3 + 256/3 + 256/16      = 144.0  -> ahead (idx 2).
  -- Round 1 left the ahead road's gain out and picked the own tile.
  TER = {}
  set(100, 100, SW); set(101, 100, SW); set(102, 100, SW)
  local s0 = { tick = 900, pf = east_route() }
  local x0, y0, i0, m0, e0, o0, a0 = BP.slow_build_pick(s0, world, info_at(100, 100), 900, 100, 100)
  check("A0: centre of a swamp run -> (102,100) idx 2", x0 == 102 and y0 == 100 and i0 == 2,
        string.format("(%s,%s) idx=%s", tostring(x0), tostring(y0), tostring(i0)))
  check("A0: own 198.67, ahead 144", near(o0, 20 + 8 + 512 / 3) and near(a0, 128 / 3 + 256 / 3 + 16),
        tostring(o0) .. "/" .. tostring(a0))

  -- F: the ahead tile is the last route tile: H = its centre (out 0).
  --   own   = 20 + 128/16 + 128/3 = 70.67; ahead = 128/3 + 128/16 = 50.67.
  TER = {}
  set(100, 100, SW); set(101, 100, SW)
  local sf = { tick = 900, pf = route({ { 100, 100 }, { 101, 100 } }) }
  local xf, _, iff, _, _, of, af = BP.slow_build_pick(sf, world, info_at(100, 100), 900, 100, 100)
  check("F: last route tile -> idx 1", xf == 101 and iff == 1, iff)
  check("F: own 70.67, ahead 50.67 (H = the tile centre)",
        near(of, 28 + 128 / 3) and near(af, 128 / 3 + 8), tostring(of) .. "/" .. tostring(af))
  set(102, 100, SW)

  -- A: the same run, the tank at x = 200 of its tile (56 wu from the east
  -- edge). own_len 56, man_out 72/4 = 18:
  --   idx1: leg 184: man 92/4 x 2 = 46, +20 = 66 >= eta 61.3 -> no.
  --   idx2: man 46 + 64 = 110, +20 = 130 < eta 61.3 + 85.3 = 146.7 -> yes.
  -- To the far edge of (102,100):
  --   own   = 18 + 20 + 56/16 + 256/3 + 256/3 = 212.17
  --   ahead = 56/3 + 256/3 + 256/16           = 120.0. A gain of 92.2.
  local IA = function() return info_at(100, 100, { wx = 100 * 256 + 200 }) end
  local st = { tick = 900, pf = east_route() }
  LOG = {}
  local x, y, idx, man, eta, own = BP.slow_build_pick(st, world, IA(), 900, 100, 100)
  check("A: picks (102,100) idx 2", x == 102 and y == 100 and idx == 2,
        string.format("(%s,%s) idx=%s", tostring(x), tostring(y), tostring(idx)))
  check("A: man 110, eta 146.7", near(man, 110) and near(eta, 440 / 3), tostring(man) .. "/" .. tostring(eta))
  local ahd = select(7, BP.slow_build_pick(st, world, IA(), 900, 100, 100))
  check("A: own-tile way 212.17", near(own, 41.5 + 512 / 3), own)
  check("A: ahead way 120", near(ahd, 56 / 3 + 256 / 3 + 16), ahd)
  local rec = BP.slow_build_tile(st, world, IA(), 900, 100, 100)
  check("A: slow_build_tile record (102,100)", rec.x == 102 and rec.y == 100)
  if HAS_PRINT2 then
    check("A: SLOW_BUILD_FWD line", logged("^SLOW_BUILD_FWD t=900 pick=%(102,100%) idx=2 man=110 eta=147 own=212 ahd=120$") ~= nil,
          LOG[1])
  end
  LOG = {}
  BP.slow_build_tile(st, world, IA(), 901, 100, 100)
  check("A: no second line while the pick holds", #LOG == 0, #LOG)

  -- A2: review 2026-12-07 fix 3. An enemy tank 6 tiles east of (102,100)
  -- (inside the keep-out radius of that tile, 8 from the own tile):
  -- builder.lua would refuse the send, so the pick falls back to the own
  -- tile. BUILDER_TRIP_LIMIT off: the old pick.
  local function ek(goal)
    return { tick = 900, pf = east_route(), goal = goal,
             perc = { enemy_tanks = { { id = 1, mx = 108, my = 100 } } } }
  end
  local ka = BP.slow_build_tile(ek(), world, IA(), 900, 100, 100)
  check("A2: refused tile ahead -> own tile", ka.x == 100 and ka.y == 100, ka.x)
  check("A2: no BUILDER_KEEPOUT line (no send was refused)", logged("BUILDER_KEEPOUT") == nil)
  check("A2: refused() says so", require("builder_keepout").refused(ek(), IA(), 102, 100) == true)
  check("A2: own tile not refused", require("builder_keepout").refused(ek(), IA(), 100, 100) == false)
  local kp = BP.slow_build_tile(ek({ kind = "pill_place" }), world, IA(), 900, 100, 100)
  check("A2: pill_place goal exempt -> (102,100)", kp.x == 102, kp.x)
  C.BUILDER_TRIP_LIMIT = false
  local ko = BP.slow_build_tile(ek(), world, IA(), 900, 100, 100)
  check("A2: BUILDER_TRIP_LIMIT off -> (102,100) as before", ko.x == 102, ko.x)
  C.BUILDER_TRIP_LIMIT = true

  -- B: the tank stands at the east edge of its swamp tile; next swamp, then
  -- road (not slow). idx1: leg 134 WU: man 67/4 x 2 = 33.5, +20 = 53.5 >=
  -- eta 134/3 = 44.7 -> no. idx2 is road -> no. The own tile.
  TER = {}
  set(100, 100, SW); set(101, 100, SW); set(102, 100, RD)
  local sb = { tick = 900, pf = east_route() }
  local ib = info_at(100, 100, { wx = 100 * 256 + 250 })
  local bx, by, bi = BP.slow_build_pick(sb, world, ib, 900, 100, 100)
  check("B: man cannot beat the tank -> own tile", bx == 100 and by == 100 and bi == 0,
        string.format("(%s,%s) idx=%s", tostring(bx), tostring(by), tostring(bi)))

  -- C: same as A (x = 200) but too few trees for a tile ahead (cost 2 + reserve 4).
  TER = {}
  set(100, 100, SW); set(101, 100, SW); set(102, 100, SW)
  local sc = { tick = 900, pf = east_route() }
  local cx, _, ci = BP.slow_build_pick(sc, world, info_at(100, 100, { trees = 5, wx = 100 * 256 + 200 }), 900, 100, 100)
  check("C: trees 5 < 2 + reserve -> own tile", cx == 100 and ci == 0, ci)

  -- D: no route -> own tile.
  local sd = { tick = 900 }
  local dx, _, di = BP.slow_build_pick(sd, world, info_at(100, 100), 900, 100, 100)
  check("D: no route -> own tile", dx == 100 and di == 0, di)

  -- G: fix 2026-12-08 (fwd_forecast). The S3 swamp s5 t=3498 case: the
  -- tank on (115,126) going east (next step (116,126)), the chain a trace of
  -- another search, (139,126) -> (138,125) -> ... -> (111,125), one row off
  -- and backwards. Old: pick (114,125) behind the tank. Now: own tile, and
  -- travel_dir falls back to the heading.
  TER = {}
  for x = 110, 140 do set(x, 125, SW); set(x, 126, SW) end
  local gpts = { { 139, 126 } }
  for x = 138, 111, -1 do gpts[#gpts + 1] = { x, 125 } end
  local sg = { tick = 3498, pf = route(gpts) }
  sg.pf.next_mx, sg.pf.next_my = 116, 126
  local IG = function() return info_at(115, 126, { wx = 115 * 256 + 200, angle = 64, speed = 12 }) end
  local gx, gy, gi = BP.slow_build_pick(sg, world, IG(), 3498, 115, 126)
  check("G: stale chain -> own tile (115,126)", gx == 115 and gy == 126 and gi == 0,
        string.format("(%s,%s) idx=%s", tostring(gx), tostring(gy), tostring(gi)))
  local _, _, gsrc = BP.travel_dir(sg, IG(), 3498)
  check("G: stale chain -> travel_dir from the heading", gsrc == "heading", gsrc)
  -- The same chain with next matching its step: used as before.
  sg.pf.next_mx, sg.pf.next_my = 114, 125
  sg._bfwd = nil
  local _, _, gsrc2 = BP.travel_dir(sg, IG(), 3499)
  check("G: next on the chain -> route", gsrc2 == "route", gsrc2)
  -- No next step (failed search): own tile.
  sg.pf.next_mx, sg.pf.next_my = -1, -1
  local hx2, _, hi2 = BP.slow_build_pick(sg, world, IG(), 3500, 115, 126)
  check("G: no next step -> own tile", hx2 == 115 and hi2 == 0, hi2)

  -- E: knob off -> own tile, no line.
  C.BUILDER_FORWARD_BIAS = false
  LOG = {}
  local se = { tick = 900, pf = east_route() }
  local re = BP.slow_build_tile(se, world, info_at(100, 100), 900, 100, 100)
  check("E: knob off -> own tile", re.x == 100 and re.y == 100)
  check("E: knob off -> no SLOW_BUILD_FWD", #LOG == 0, #LOG)
  C.BUILDER_FORWARD_BIAS = true
  TER = {}
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
