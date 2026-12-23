-- =========================================================================
-- test_pt2_dbl_can_win_factors.lua -- standalone unit tests (2026-12-08) for
-- C.PT2_DBL_CAN_WIN_FACTORS (bug fix Dec 8 2026: gate compares the same
-- factored costs the pool-6 pick uses).
--
-- The PT2_DBL_CAN_WIN gate skips the double-take lookup for a pill that
-- cannot beat the best other pool-6 row at the double-take price. It
-- compared RAW costs, but pool 6 picks on factored costs
-- (POOL6_PICK_WITH_FACTORS: raw x phase weight x influence x neutral own
-- ground). So it skipped cheap neutral pills in our ground.
--
-- Case g06 oil50 bot 1 t~23950: #11 neutral in our ground, raw 405, tank
-- beside it (phase weight 0.6); #5 raw 86, influence 0, far away (1.0).
--   raw gate:      405 x 0.6 = 243 >= 86 -> skipped
--   factored gate: 243 x 0.6 x 0.5 x 0.75 = 54.7 < 86 -> looked at
-- cpf.influence_at is stubbed. No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_pt2_dbl_can_win_factors.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local C   = require("constants")
-- These cases lean on the old x0.75 for every neutral pill; the
-- NEUTRAL_NEAR_ENEMY_ONLY rule (2026-12-18) is tested in test_pool6_neutral.
C.NEUTRAL_NEAR_ENEMY_ONLY = false
_G.TERRAIN_MASK = 0x0F
_G.TERRAIN_MINE_FLAG = 0x40
_G.get_terrain = function() return C.T_GRASS end

local cpf = require("cpathfinder")
local G   = require("goals")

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

local INF = {}
cpf.influence_at = function(mx, my) return INF[my * 256 + mx] or 0 end

local SAVE = { C.PT2_DBL_CAN_WIN_FACTORS, C.POOL6_PICK_WITH_FACTORS,
               C.NEUTRAL_PILL_OWN_GROUND_FACTOR, C.PT2_DOUBLE_TAKE_MULT }
local function restore()
  C.PT2_DBL_CAN_WIN_FACTORS, C.POOL6_PICK_WITH_FACTORS,
    C.NEUTRAL_PILL_OWN_GROUND_FACTOR, C.PT2_DOUBLE_TAKE_MULT =
    SAVE[1], SAVE[2], SAVE[3], SAVE[4]
end

print("defaults and presets")
check("PT2_DBL_CAN_WIN_FACTORS default true", C.PT2_DBL_CAN_WIN_FACTORS == true)
check("PT2_DOUBLE_TAKE_MULT 0.6", C.PT2_DOUBLE_TAKE_MULT == 0.6, C.PT2_DOUBLE_TAKE_MULT)
for _, pn in ipairs({ "keel", "mast" }) do
  check(pn .. ": PT2_DBL_CAN_WIN_FACTORS false", C.PRESETS[pn].PT2_DBL_CAN_WIN_FACTORS == false)
end
check("middle attack_pill weight 0.6", C.PHASE_WEIGHTS.middle.attack_pill == 0.6)

-- The scene. #11 at (100,100) in our ground (influence 80), tank on it.
-- #5 at (140,140) (80 squares away), influence 0. #7 at (101,101) for the
-- enemy-ground case. The pill under test is `id`; `rows` are the others.
local function scene(rows)
  INF = { [100 * 256 + 100] = 80 }
  local pills = {
    [11] = { owner = "neutral", health = 15, mx = 100, my = 100 },
    [5]  = { owner = "hostile", health = 15, mx = 140, my = 140 },
  }
  local cc = {}
  for _, r in ipairs(rows) do
    cc["6:" .. r.id] = { cost = r.cost, _p = 6, _id = r.id, _mx = pills[r.id] and pills[r.id].mx or r.mx,
                         _my = pills[r.id] and pills[r.id].my or r.my }
    if r.pill then pills[r.id] = r.pill end
  end
  local state = { phase = "middle", tick = 23950, cost_cache = cc }
  local world = { pills = pills }
  local info = { armour = 40, tankx = 100 * 256 + 128, tanky = 100 * 256 + 128 }
  return state, world, info
end

local function gate(state, world, info, id)
  return G.gate_dbl_can_win(state, world, info, id, world.pills[id], 23950)
end

print("g06 case: neutral #11 in our ground vs #5 raw 86")
local st, w, inf = scene({ { id = 11, cost = 405 }, { id = 5, cost = 86 } })
C.PT2_DBL_CAN_WIN_FACTORS = false
check("knob off (old raw gate): #11 skipped", gate(st, w, inf, 11) == false)
C.PT2_DBL_CAN_WIN_FACTORS = true
check("knob on: #11 looked at (54.7 < 86)", gate(st, w, inf, 11) == true)
local pw, im, nm = G.pool6_pick_factors(st, inf, 100, 100, w.pills[11])
check("#11 factors 0.6 x 0.5 x 0.75",
  math.abs(pw - 0.6) < 1e-9 and im == 0.5 and nm == 0.75, string.format("%.3f %.2f %.2f", pw, im, nm))
check("hand check 405 x 0.6 x 0.6 x 0.5 x 0.75 = 54.7",
  math.abs(405 * 0.6 * pw * im * nm - 54.675) < 1e-6)
-- #5 is far (phase weight 1.0) with influence 0: factor 1.0, so 86 stays 86.
local pw5, im5, nm5 = G.pool6_pick_factors(st, inf, 140, 140, w.pills[5])
check("#5 factor 1.0", pw5 * im5 * nm5 == 1.0, pw5 * im5 * nm5)

print("cached factors from the pool-6 pick")
st.pool_partial = { [6] = { candidates = {
  { id = 11, mx = 100, my = 100, cost = 405, obj = w.pills[11] },
  { id = 5,  mx = 140, my = 140, cost = 86,  obj = w.pills[5] },
}, best_cost = 86, best_id = 5 } }
G.repick_pool6_with_factors(st, inf)
check("pick caches #5 factor 1.0", st._p6_pf and st._p6_pf[5] == 1.0)
check("pick caches #11 factor 0.225", st._p6_pf and math.abs(st._p6_pf[11] - 0.225) < 1e-9)
check("pick keeps #5 (#11: 405 x 0.225 = 91.1 > 86)", st.pool_partial[6].best_id == 5)
check("gate with cache: #11 looked at", gate(st, w, inf, 11) == true)
-- A cached factor is used as is: x2 on #5 makes it 172.
st._p6_pf[5] = 2.0
check("cached 2.0 on #5 (172): #11 looked at", gate(st, w, inf, 11) == true)
st._p6_pf[5] = 0.5   -- 43 < 54.7
check("cached 0.5 on #5 -> #11 skipped", gate(st, w, inf, 11) == false)
st._p6_pf = nil

print("enemy-ground pill (x2) is still skipped")
-- #7 hostile in their ground (influence -80) beside the tank, raw 405.
-- 405 x 0.6 x 0.6 x 2 = 291.6 >= 86.
st, w, inf = scene({ { id = 7, cost = 405, mx = 101, my = 101,
                       pill = { owner = "hostile", health = 15, mx = 101, my = 101 } },
                     { id = 5, cost = 86 } })
INF[101 * 256 + 101] = -80
check("#7 enemy ground skipped", gate(st, w, inf, 7) == false)

print("our attack_pill target is always looked at")
st, w, inf = scene({ { id = 11, cost = 5000 }, { id = 5, cost = 86 } })
st.goal = { kind = "attack_pill", target_id = 11 }
check("target #11 at raw 5000 looked at", gate(st, w, inf, 11) == true)
st.goal = nil
check("same pill, not the target: skipped", gate(st, w, inf, 11) == false)

print("POOL6_PICK_WITH_FACTORS off and neutral factor 1.0 = old raw gate")
st, w, inf = scene({ { id = 11, cost = 405 }, { id = 5, cost = 86 } })
C.POOL6_PICK_WITH_FACTORS = false
local nf0 = C.NEUTRAL_PILL_OWN_GROUND_FACTOR
C.NEUTRAL_PILL_OWN_GROUND_FACTOR = 1.0
check("pick factors off: #11 skipped (raw 243 >= 86)", gate(st, w, inf, 11) == false)

print("round 4 finding 17: only NEUTRAL_PILL_OWN_GROUND_FACTOR on = factored gate")
-- #11 raw 405 x 0.6 = 243; x neutral 0.75 = 182.25. #5 raw 200 (factor 1).
C.NEUTRAL_PILL_OWN_GROUND_FACTOR = 1.0
st, w, inf = scene({ { id = 11, cost = 405 }, { id = 5, cost = 200 } })
check("neutral factor 1.0: raw 243 >= 200 -> skipped", gate(st, w, inf, 11) == false)
C.NEUTRAL_PILL_OWN_GROUND_FACTOR = 0.75
st, w, inf = scene({ { id = 11, cost = 405 }, { id = 5, cost = 200 } })
check("neutral factor 0.75: 182.25 < 200 -> looked at (as the pick)", gate(st, w, inf, 11) == true)
C.NEUTRAL_PILL_OWN_GROUND_FACTOR = nf0
C.POOL6_PICK_WITH_FACTORS = true

print("round 4 finding 17: factor written for every candidate, rebuilt each pick")
st, w, inf = scene({ { id = 11, cost = 405 }, { id = 5, cost = 86 } })
st.cost_cache["6:11"]._reject = "armour_too_low"
st._p6_pf = { [11] = 1.0, [99] = 3.0 }   -- old opening-phase row, gone row
st.pool_partial = { [6] = { candidates = {
  { id = 11, mx = 100, my = 100, cost = 405, obj = w.pills[11] },
  { id = 5,  mx = 140, my = 140, cost = 86,  obj = w.pills[5] },
}, best_cost = 86, best_id = 5 } }
G.repick_pool6_with_factors(st, inf)
check("rejected #11: factor rewritten (0.225)", math.abs((st._p6_pf[11] or 0) - 0.225) < 1e-9, st._p6_pf[11])
check("row not in the pick: dropped", st._p6_pf[99] == nil)
check("rejected #11 not picked", st.pool_partial[6].best_id == 5)

print("discounted last cost: the gate divides the old discount out")
st, w, inf = scene({ { id = 11, cost = 405 * 0.6 }, { id = 5, cost = 86 } })
st.cost_cache["6:11"]._dbl = { mult = 0.6 }
check("full 405 recovered: looked at", gate(st, w, inf, 11) == true)

print("raw cheaper rows: no change")
st, w, inf = scene({ { id = 11, cost = 100 }, { id = 5, cost = 86 } })
check("100 x 0.6 = 60 < 86: looked at either way", gate(st, w, inf, 11) == true)
C.PT2_DBL_CAN_WIN_FACTORS = false
check("knob off: looked at", gate(st, w, inf, 11) == true)
C.PT2_DBL_CAN_WIN_FACTORS = true

print("debug log line (throttled)")
_G.BRAIN_DEBUG_MODE = true
st, w, inf = scene({ { id = 7, cost = 405, mx = 101, my = 101,
                       pill = { owner = "hostile", health = 15, mx = 101, my = 101 } },
                     { id = 5, cost = 86 } })
INF[101 * 256 + 101] = -80
local ok1 = pcall(G.gate_dbl_can_win, st, w, inf, 7, w.pills[7], 1000)
if HAS_PRINT2 then
  check("skip logs without error", ok1 and st._dbl_cw_log and st._dbl_cw_log[7] == 1000)
end
G.gate_dbl_can_win(st, w, inf, 7, w.pills[7], 1100)
if HAS_PRINT2 then
  check("throttled: no new line 100 ticks later", st._dbl_cw_log[7] == 1000)
end
G.gate_dbl_can_win(st, w, inf, 7, w.pills[7], 1250)
if HAS_PRINT2 then
  check("new line after 250 ticks", st._dbl_cw_log[7] == 1250)
end
_G.BRAIN_DEBUG_MODE = nil

print("PT2_DBL_CAN_WIN_EXCLUDE: a row without the drops + a fresh qualifying entry")
-- g13n case: #7 raw 405 has no _dbl (priced before the shadow run), the
-- gate skips it (291.6 >= 86). A fresh entry that qualifies lets it
-- through once, so the row is priced with the drops.
check("EXCLUDE default true", C.PT2_DBL_CAN_WIN_EXCLUDE == true)
for _, pn in ipairs({ "keel", "mast" }) do
  check(pn .. ": PT2_DBL_CAN_WIN_EXCLUDE false", C.PRESETS[pn].PT2_DBL_CAN_WIN_EXCLUDE == false)
end
local D = require("pt2_dbl")
check("peek: no store -> nil", D.peek({}, { pills = {} }, {}, 7, 100) == nil)
local peek0 = D.peek
local ENT = { safe = true, kills = 2, ids = { 7, 8 }, pills = 0, carried = 0, trees = 0, trees_need = 0 }
local PEEK = nil
D.peek = function(state, world, info, id, now) return PEEK end
local function ex_scene()
  local a, b, c = scene({ { id = 7, cost = 405, mx = 101, my = 101,
                            pill = { owner = "hostile", health = 15, mx = 101, my = 101 } },
                          { id = 5, cost = 86 } })
  INF[101 * 256 + 101] = -80
  return a, b, c
end
st, w, inf = ex_scene()
check("no entry: skipped as before", gate(st, w, inf, 7) == false)
PEEK = ENT
check("qualifying entry: looked at", gate(st, w, inf, 7) == true)
PEEK = { safe = false, kills = 2, ids = { 7, 8 }, pills = 0, carried = 0, trees = 0, trees_need = 0 }
check("unsafe entry: skipped", gate(st, w, inf, 7) == false)
PEEK = nil
D.note_q(st, 7, "7-8")
check("stale entry that qualified last: looked at (rerun)", gate(st, w, inf, 7) == true)
check("last_q holds the chain", D.last_q(st, 7) == "7-8")
D.note_q(st, 7, nil)
check("last entry did not qualify: skipped", gate(st, w, inf, 7) == false)
PEEK = ENT
st.cost_cache["6:7"]._dbl = { mult = 0.6 }
st.cost_cache["6:7"].cost = 405 * 0.6
check("row already has _dbl: the normal compare (skipped)", gate(st, w, inf, 7) == false)
st, w, inf = ex_scene()
C.PT2_DBL_CAN_WIN_EXCLUDE = false
check("knob off: skipped (old gate)", gate(st, w, inf, 7) == false)
C.PT2_DBL_CAN_WIN_EXCLUDE = true
_G.BRAIN_DEBUG_MODE = true
check("debug log line without error", pcall(gate, st, w, inf, 7))
_G.BRAIN_DEBUG_MODE = nil
D.peek = peek0

restore()
print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
