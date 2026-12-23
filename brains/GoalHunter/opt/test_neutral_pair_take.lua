-- =========================================================================
-- test_neutral_pair_take.lua -- standalone unit tests (2026-12-12) for
-- C.NEUTRAL_PAIR_TAKE and C.NEUTRAL_PAIR_MULT (goals.lua
-- M.neutral_pair_partner, M.neutral_pair_mult, the gate_dbl_can_win divide).
--
-- Case g13 Oil bot 1 (Sonny), brain ticks ~36,900-41,350: neutral pills 12
-- (129,122) and 13 (130,122) side by side. Each pool-6 row paid ~94
-- crossfire for the other pill, and the double take never qualified (no
-- safe chain), so the pair never won pool 6. On: the partner's crossfire
-- leaves the row and the row is x NEUTRAL_PAIR_MULT (false = the double
-- take's PT2_DOUBLE_TAKE_MULT).
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_neutral_pair_take.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C   = require("constants")
_G.TERRAIN_MASK = 0x0F
_G.TERRAIN_MINE_FLAG = 0x40
_G.get_terrain = function() return C.T_GRASS end

local cpf = require("cpathfinder")
local G   = require("goals")
local PC  = require("pt2_claim")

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

cpf.influence_at = function() return 0 end

local SAVE = { C.NEUTRAL_PAIR_TAKE, C.NEUTRAL_PAIR_MULT, C.PT2_DOUBLE_TAKE_MULT, C.PT2_CHAIN_CLAIM }
-- 2026-12-12: HELM default is false (the code stays for later). The rule
-- checks below run with the knob on; restore() puts it back on.
local DEFAULT_PAIR = C.NEUTRAL_PAIR_TAKE
SAVE[1] = true
C.NEUTRAL_PAIR_TAKE = true
local function restore()
  C.NEUTRAL_PAIR_TAKE, C.NEUTRAL_PAIR_MULT, C.PT2_DOUBLE_TAKE_MULT, C.PT2_CHAIN_CLAIM =
    SAVE[1], SAVE[2], SAVE[3], SAVE[4]
end

print("defaults and presets")
check("NEUTRAL_PAIR_TAKE default false (2026-12-12)", DEFAULT_PAIR == false, DEFAULT_PAIR)
check("NEUTRAL_PAIR_MULT default 0.6", C.NEUTRAL_PAIR_MULT == 0.6)
for _, pn in ipairs({ "keel", "mast" }) do
  check(pn .. ": NEUTRAL_PAIR_TAKE false", C.PRESETS[pn].NEUTRAL_PAIR_TAKE == false)
end

print("NEUTRAL_PAIR_MULT: false = PT2_DOUBLE_TAKE_MULT, a number = its own")
C.NEUTRAL_PAIR_MULT = false
check("false -> PT2_DOUBLE_TAKE_MULT 0.6", G.neutral_pair_mult() == 0.6, G.neutral_pair_mult())
C.PT2_DOUBLE_TAKE_MULT = 0.7
check("false follows PT2_DOUBLE_TAKE_MULT (0.7)", G.neutral_pair_mult() == 0.7, G.neutral_pair_mult())
C.NEUTRAL_PAIR_MULT = 0.6
check("0.6 -> 0.6 (own number)", G.neutral_pair_mult() == 0.6, G.neutral_pair_mult())
C.NEUTRAL_PAIR_MULT = 0.5
check("0.5 -> 0.5, not PT2_DOUBLE_TAKE_MULT", G.neutral_pair_mult() == 0.5, G.neutral_pair_mult())
restore()

-- g13 numbers: #13 raw 315 with ~94 partner crossfire.
print("g13 hand check: (315 - 94) x mult")
for _, m in ipairs({ false, 0.6 }) do
  C.NEUTRAL_PAIR_MULT = m
  local after = (315 - 94) * G.neutral_pair_mult()
  check(string.format("MULT=%s: 221 x 0.6 = 132.6 < attack_base 173.8", tostring(m)),
    math.abs(after - 132.6) < 1e-9 and after < 173.8, after)
  check(string.format("MULT=%s: factored 132.6 x 0.734 < pill 5 121.8", tostring(m)),
    after * 0.734 < 121.8, after * 0.734)
end
restore()

-- The scene: #12 (129,122) and #13 (130,122) neutral, #2 hostile (127,116).
local function scene()
  local pills = {
    [12] = { owner = "neutral", health = 13, mx = 129, my = 122 },
    [13] = { owner = "neutral", health = 15, mx = 130, my = 122 },
    [2]  = { owner = "hostile", health = 15, mx = 127, my = 116 },
  }
  return { tick = 40800, phase = "middle" }, { pills = pills }, { player_number = 1 }
end
local function partner(st, w, inf, id)
  return G.neutral_pair_partner(st, w, inf, id, w.pills[id], 40800)
end

print("partner rule")
local st, w, inf = scene()
check("#13 -> partner #12", partner(st, w, inf, 13) == 12, partner(st, w, inf, 13))
check("#12 -> partner #13", partner(st, w, inf, 12) == 13, partner(st, w, inf, 12))
check("hostile #2 has no pair", partner(st, w, inf, 2) == nil)
C.NEUTRAL_PAIR_TAKE = false
check("knob off: no partner", partner(st, w, inf, 13) == nil)
restore()
w.pills[12].mx, w.pills[12].my = 129, 121
check("diagonal neighbour is a partner", partner(st, w, inf, 13) == 12)
w.pills[12].mx, w.pills[12].my = 128, 122
check("two squares away: no partner", partner(st, w, inf, 13) == nil)
st, w, inf = scene()
w.pills[12].owner = "hostile"
check("hostile neighbour: no partner", partner(st, w, inf, 13) == nil)
check("hostile target: no partner", partner(st, w, inf, 12) == nil)
st, w, inf = scene()
w.pills[12].owner = "friendly"
check("our pill beside: no partner", partner(st, w, inf, 13) == nil)
st, w, inf = scene()
w.pills[12].health = 0
check("dead neighbour: no partner", partner(st, w, inf, 13) == nil)
check("dead target: no partner", partner(st, w, inf, 12) == nil)
st, w, inf = scene()
w.pills[12].in_tank = true
check("carried neighbour: no partner", partner(st, w, inf, 13) == nil)
st, w, inf = scene()
w.pills[14] = { owner = "neutral", health = 15, mx = 131, my = 123 }
check("two partners: lowest id (#12)", partner(st, w, inf, 13) == 12)

print("ally claim on the partner (PT2_CHAIN_CLAIM)")
st, w, inf = scene()
local real = PC.chain_ally_claimed
local seen
PC.chain_ally_claimed = function(s, ids, now, pn)
  seen = { ids[1], ids[2], now, pn }
  if ids[2] == 12 then return 12, 0 end
  return nil
end
check("claimed partner: no pair", partner(st, w, inf, 13) == nil)
check("claim test asked with {target, partner}, our pn",
  seen and seen[1] == 13 and seen[2] == 12 and seen[3] == 40800 and seen[4] == 1)
C.PT2_CHAIN_CLAIM = false
check("PT2_CHAIN_CLAIM off: claim not asked, pair kept", partner(st, w, inf, 13) == 12)
PC.chain_ally_claimed = real
restore()

print("gate_dbl_can_win divides the pair multiplier out")
-- #13 last row 315 x 0.6 = 189 (pair price). Without the divide the gate
-- would test 189 x 0.6 = 113.4 < 150 (looked at); with it 315 x 0.6 = 189 >= 150.
C.PT2_DBL_CAN_WIN_FACTORS = false
st, w, inf = scene()
st.cost_cache = {
  ["6:13"] = { cost = 315 * 0.6, _p = 6, _id = 13, _mx = 130, _my = 122, _npair = { mult = 0.6 } },
  ["6:2"]  = { cost = 150, _p = 6, _id = 2, _mx = 127, _my = 116 },
}
check("full 315 recovered: skipped (189 >= 150)",
  G.gate_dbl_can_win(st, w, inf, 13, w.pills[13], 40800) == false)
st.cost_cache["6:13"]._npair = nil
check("without _npair: 113.4 < 150, looked at",
  G.gate_dbl_can_win(st, w, inf, 13, w.pills[13], 40800) == true)
C.PT2_DBL_CAN_WIN_FACTORS = true

restore()
print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
