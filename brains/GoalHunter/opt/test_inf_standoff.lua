-- =========================================================================
-- test_inf_standoff.lua -- standalone unit tests (2026-12-21) for
-- C.INF_STANDOFF_GRID (REFIT infstand).
--
-- hvm23 r01_g05_chew t=23505: the main influence grid had no base stamps
-- (13 live pills > INF_BASES_MAX_LIVE_PILLS), so pill #4 read +11 at its
-- square and the take won. Its standoff point sat between MAST bases. The
-- standoff grid (pills AND bases always stamped) is read at the standoff
-- point only:
--   cost: x INF_STANDOFF_MULT when the point reads <= INF_STANDOFF_AT; with
--         the x2 of INF_HOSTILE_X2_AT the larger mult wins (not the product);
--   rank: of the same safe and kills, a point that reads <= INF_STANDOFF_AT
--         ranks after the points above it (pilltake_v2.M.better).
-- cpf.influence_at and cpf_standoff_influence_at are stubbed. No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_inf_standoff.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C   = require("constants")
_G.TERRAIN_MASK = 0x0F
_G.TERRAIN_MINE_FLAG = 0x40
_G.get_terrain = function() return C.T_GRASS end

-- the standoff grid read (the C binding), by map square
local SO = {}
_G.cpf_standoff_influence_at = function(x, y) return SO[y * 256 + x] or 0 end

local cpf = require("cpathfinder")
local G   = require("goals")
local V2  = require("pilltake_v2")

local INF = {}
cpf.influence_at = function(mx, my) return INF[my * 256 + mx] or 0 end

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

print("defaults and presets")
check("INF_STANDOFF_GRID true", C.INF_STANDOFF_GRID == true)
check("INF_STANDOFF_AT -50", C.INF_STANDOFF_AT == -50, C.INF_STANDOFF_AT)
check("INF_STANDOFF_MULT 1.5", C.INF_STANDOFF_MULT == 1.5, C.INF_STANDOFF_MULT)
for _, pn in ipairs({ "keel", "mast" }) do
  check(pn .. ": INF_STANDOFF_GRID false", C.PRESETS[pn].INF_STANDOFF_GRID == false)
end

print("cost rule (M.standoff_inf_mult)")
local pill4 = { owner = "hostile", health = 15, mx = 141, my = 126 }
local st = { phase = "middle", tick = 23505,
             cost_cache = { ["6:4"] = { cost = 163.4, _so_mx = 146, _so_my = 131, _so_src = "dbl" } } }
SO = { [131 * 256 + 146] = -50 }
local m = G.standoff_inf_mult(st, 4, pill4, 1.0)
check("point at the level (-50): x1.5", m == 1.5, m)
SO = { [131 * 256 + 146] = -49 }
check("point above the level (-49): x1", G.standoff_inf_mult(st, 4, pill4, 1.0) == 1.0)
SO = { [131 * 256 + 146] = -90 }
check("x2 at the pill square and x1.5 at the point: x2 (larger, not 3)",
  G.standoff_inf_mult(st, 4, pill4, 2.0) == 2.0)
check("our ground at the pill (x0.5), hostile point: x1.5",
  G.standoff_inf_mult(st, 4, pill4, 0.5) == 1.5)
check("no point known: im", G.standoff_inf_mult(st, 9, pill4, 1.0) == 1.0)
-- the take's own plan point wins over the priced point
st.goal = { kind = "attack_pill", mx = 141, my = 126,
            _pt2 = { pt = { px = 145 * 256 + 20, py = 120 * 256 + 200 } } }
local m2, sx, sy, src = G.standoff_inf_mult(st, 4, pill4, 1.0)
check("plan point (145,120) reads 0: x1", m2 == 1.0 and sx == nil, tostring(m2))
SO[120 * 256 + 145] = -70
m2, sx, sy, src = G.standoff_inf_mult(st, 4, pill4, 1.0)
check("plan point (145,120) reads -70: x1.5 from the plan",
  m2 == 1.5 and sx == 145 and sy == 120 and src == "plan",
  string.format("%s %s %s %s", tostring(m2), tostring(sx), tostring(sy), tostring(src)))
st.goal = nil
C.INF_STANDOFF_GRID = false
check("knob off: im", G.standoff_inf_mult(st, 4, pill4, 1.0) == 1.0)
C.INF_STANDOFF_GRID = true

print("pool-6 pick: the deep standoff point loses")
-- g05 numbers: #4 raw 163.4 x 0.751 = 122.7; #6 raw 165.5 x 0.751 x 0.95
INF = {}
local saveW = C.POOL6_PICK_WITH_FACTORS
C.POOL6_PICK_WITH_FACTORS = true
local pill6 = { owner = "hostile", health = 15, mx = 139, my = 122 }
local w = { pills = { [4] = pill4, [6] = pill6 } }
st = { phase = "middle", tick = 23505, world = w,
       cost_cache = { ["6:4"] = { cost = 120, _so_mx = 146, _so_my = 131 },
                      ["6:6"] = { cost = 150, _so_mx = 135, _so_my = 118 } },
       pool_partial = { [6] = { candidates = {
         { id = 4, mx = 141, my = 126, cost = 120, obj = pill4 },
         { id = 6, mx = 139, my = 122, cost = 150, obj = pill6 } }, best_cost = 120, best_id = 4 } } }
local info = { armour = 40, tankx = 100 * 256, tanky = 100 * 256 }
SO = {}
G.repick_pool6_with_factors(st, info)
check("no hostile point: #4 (120) wins", st.pool_partial[6].best_id == 4, st.pool_partial[6].best_id)
SO = { [131 * 256 + 146] = -80 }
G.repick_pool6_with_factors(st, info)
check("#4 point at -80: 120 x 1.5 = 180 > 150, #6 wins", st.pool_partial[6].best_id == 6,
  st.pool_partial[6].best_id)
check("pick caches #4 factor x1.5", st._p6_pf and math.abs(st._p6_pf[4] / st._p6_pf[6] - 1.5) < 1e-9)
C.POOL6_PICK_WITH_FACTORS = saveW

print("rank rule (pilltake_v2.M.better)")
local opt = { so_inf_on = true, so_inf_at = -50 }
-- a: the deep point, better score; b: the point above the level
local a = { safe = true, kills = 2, score = 100, px = 146 * 256 + 16, py = 131 * 256 + 84, deg = 142, radius = 7.4 }
local b = { safe = true, kills = 2, score = 140, px = 145 * 256 + 20, py = 120 * 256 + 200, deg = 10, radius = 7.4 }
SO = { [131 * 256 + 146] = -80, [120 * 256 + 145] = -10 }
check("same safe and kills: the hostile point ranks after", V2.better(b, a, 8, 40, false, false, false, false, opt) == true
  and V2.better(a, b, 8, 40, false, false, false, false, opt) == false)
local k1, key = V2.better_key(b, a, 8, 40, false, false, false, false, opt)
check("better_key says so_inf", k1 == true and key == "so_inf", tostring(key))
check("key off: the better score wins", V2.better(a, b, 8, 40, false, false, false, false, {}) == true)
a.kills = 3
check("more kills still wins over the level", V2.better(a, b, 8, 40, false, false, false, false, opt) == true)
a.kills = 2; a.safe = false
check("safe still wins over the level", V2.better(b, a, 8, 40, false, false, false, false, opt) == true)
a.safe = true
SO[120 * 256 + 145] = -60
check("both hostile: the old keys decide", V2.better(a, b, 8, 40, false, false, false, false, opt) == true)

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
