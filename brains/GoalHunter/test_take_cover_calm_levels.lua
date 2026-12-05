-- =========================================================================
-- test_take_cover_calm_levels.lua — standalone unit tests (2026-12-05) for
-- C.TAKE_COVER_CALM_LEVELS and its helpers goals.take_cover_calm_level,
-- goals.take_cover_calm_far_w and goals.take_cover_calm_gate.
--
-- The case: debug session 20261205_115959_1_shakedown_bcb bot1 t=5347.
-- Tank (118,114), 0 shells, armour 35/40, carry 0, builder alive. Two
-- enemies in the far ring (12.0 and 14.1 tiles, w 0.25 each): here en 0.50,
-- pick en 0, danger margin 0.50 * 20 = 10 >= 8, so a calm take_cover (224)
-- beat refuel_at_base (300.5). With the knob on that is level 0: the far
-- ring is ignored (margin 0) and the 0-shell refuel rule blocks the bid.
-- Checks: the level table; far weights; effect A at each level; effect B
-- at each level; near-ring enemies always in full; knob off = the old gate;
-- the knob is on by default and off in PRESETS.keel and PRESETS.mast.
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_take_cover_calm_levels.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C = require("constants")
local G = require("goals")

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
local function near(a, b) return math.abs(a - b) < 1e-9 end

local IN, OUT, DEAD = C.LGM_INTANK, C.LGM_MOVING, C.LGM_DEAD
local function info(carry, man, shells)
  return { carried_pills = carry, man_status = man, shells = shells or 20 }
end
-- Tile terms as tc_safety / TCX.safety leave them.
local function tile(n_near, n_far, expo)
  return {
    enemy = n_near * C.IMD_ODDS_W_NEAR + n_far * C.IMD_ODDS_W_FAR,
    enemy_far = n_far * C.IMD_ODDS_W_FAR, n_enemy_far = n_far,
    expo = expo or 0,
  }
end
local function dmargin(here, best)
  return C.TAKE_COVER_W_EXPO * (here.expo - best.expo)
       + C.TAKE_COVER_W_ENEMY * (here.enemy - best.enemy)
end
local REFUEL = { pool_cache = { [1] = { cost = 300.5,
  goal = { kind = "refuel_at_base", mx = 1, my = 1 } } } }
local NOREFUEL = { pool_cache = {} }
-- Does the calm branch fire? Same test as eval_take_cover.
local function fires(g) return (not g.block) and g.margin >= g.need end

print("0. knob defaults")
do
  check("TAKE_COVER_CALM_LEVELS on", C.TAKE_COVER_CALM_LEVELS == true)
  check("keel off", C.PRESETS.keel.TAKE_COVER_CALM_LEVELS == false)
  check("mast off", C.PRESETS.mast.TAKE_COVER_CALM_LEVELS == false)
  check("FAR_W_L0 = 0", C.TAKE_COVER_CALM_FAR_W_L0 == 0)
  check("FAR_W_L1 = 0.125", C.TAKE_COVER_CALM_FAR_W_L1 == 0.125)
  check("L1_NO_SHELL_MARGIN = 12", C.TAKE_COVER_CALM_L1_NO_SHELL_MARGIN == 12)
end

print("1. risk level table")
do
  local L = G.take_cover_calm_level
  check("carry 0 in tank -> 0", L(info(0, IN)) == 0)
  check("carry 1 in tank -> 0", L(info(1, IN)) == 0)
  check("carry 1 builder out on a job -> 0", L(info(1, OUT)) == 0)
  check("carry 0 builder dead -> 1", L(info(0, DEAD)) == 1)
  check("carry 1 builder dead -> 1", L(info(1, DEAD)) == 1)
  check("carry 2 in tank -> 1", L(info(2, IN)) == 1)
  check("carry 2 out -> 1", L(info(2, OUT)) == 1)
  check("carry 2 dead -> 2", L(info(2, DEAD)) == 2)
  check("carry 3 in tank -> 2", L(info(3, IN)) == 2)
  check("carry 5 out -> 2", L(info(5, OUT)) == 2)
  check("no carried_pills field -> 0", L({ man_status = IN }) == 0)
end

print("2. far weights")
do
  check("L0 0", G.take_cover_calm_far_w(0) == 0)
  check("L1 0.125", G.take_cover_calm_far_w(1) == 0.125)
  check("L2 = IMD_ODDS_W_FAR", G.take_cover_calm_far_w(2) == C.IMD_ODDS_W_FAR)
end

print("3. t=5347: carry 0, builder alive, 0 shells, two far enemies, refuel in pool")
do
  local here, best = tile(0, 2), tile(0, 0)
  local dm = dmargin(here, best)
  check("old danger margin 10", near(dm, 10), dm)
  local g = G.take_cover_calm_gate(REFUEL, info(0, IN, 0), here, best, dm)
  check("level 0", g.level == 0, g.level)
  check("calm margin 0 (far ring ignored)", near(g.margin, 0), g.margin)
  check("blocked by 0 shells + refuel", g.block == true)
  check("no calm take_cover", not fires(g))
  check("why names level 0", g.why:find("calm_level=0 (carry 0, builder in tank): far ring ignored", 1, true) ~= nil, g.why)
  -- A alone also stops it: same tile, shells in hand.
  local g2 = G.take_cover_calm_gate(REFUEL, info(0, IN, 20), here, best, dm)
  check("with shells: not blocked", not g2.block)
  check("with shells: A alone stops it (0 < 8)", not fires(g2), g2.margin)
end

print("4. effect A by level (two far enemies, shells in hand)")
do
  local here, best = tile(0, 2), tile(0, 0)
  local dm = dmargin(here, best)
  local g1 = G.take_cover_calm_gate(NOREFUEL, info(2, IN), here, best, dm)
  check("L1 margin 5 (0.125*2*20)", near(g1.margin, 5), g1.margin)
  check("L1 does not fire (5 < 8)", not fires(g1))
  local g2 = G.take_cover_calm_gate(NOREFUEL, info(3, IN), here, best, dm)
  check("L2 margin 10 (as today)", g2.margin == dm, g2.margin)
  check("L2 fires", fires(g2))
  -- Far ring re-weighted on the pick too: pick has one far enemy.
  local bb = tile(0, 1)
  local dmb = dmargin(here, bb)
  local g3 = G.take_cover_calm_gate(NOREFUEL, info(2, IN), here, bb, dmb)
  check("L1 here 2 far, pick 1 far: margin 2.5", near(g3.margin, 2.5), g3.margin)
end

print("5. near ring always full weight")
do
  -- here: one near + one far; pick: none. Old margin 20.
  local here, best = tile(1, 1), tile(0, 0)
  local dm = dmargin(here, best)
  check("old margin 20", near(dm, 20), dm)
  local g0 = G.take_cover_calm_gate(NOREFUEL, info(0, IN), here, best, dm)
  check("L0 margin 15 (near 0.75*20)", near(g0.margin, 15), g0.margin)
  check("L0 still fires on a near enemy", fires(g0))
  local g1 = G.take_cover_calm_gate(NOREFUEL, info(0, DEAD), here, best, dm)
  check("L1 margin 17.5", near(g1.margin, 17.5), g1.margin)
  -- pill fire is unchanged.
  local hp, bp = tile(0, 0, 60), tile(0, 0, 0)
  local gp = G.take_cover_calm_gate(NOREFUEL, info(0, IN), hp, bp, dmargin(hp, bp))
  check("L0 pill fire 60*0.15 = 9 kept", near(gp.margin, 9), gp.margin)
end

print("6. effect B: 0 shells + refuel in pool")
do
  local here, best = tile(1, 0), tile(0, 0)   -- near enemy: margin 15
  local dm = dmargin(here, best)
  local g0 = G.take_cover_calm_gate(REFUEL, info(0, IN, 0), here, best, dm)
  check("L0 blocked even with a near enemy", g0.block == true and not fires(g0))
  local g0n = G.take_cover_calm_gate(NOREFUEL, info(0, IN, 0), here, best, dm)
  check("L0 no refuel row: not blocked", not g0n.block and fires(g0n))
  local g0s = G.take_cover_calm_gate(REFUEL, info(0, IN, 5), here, best, dm)
  check("L0 with 5 shells: not blocked", not g0s.block and fires(g0s))
  local rej = { pool_cache = { [1] = { cost = 1e30,
    goal = { kind = "refuel_at_base", mx = 1, my = 1 } } } }
  local g0r = G.take_cover_calm_gate(rej, info(0, IN, 0), here, best, dm)
  check("L0 refuel row at reject cost: not blocked", not g0r.block)
  local g1 = G.take_cover_calm_gate(REFUEL, info(2, IN, 0), here, best, dm)
  check("L1 need 12", g1.need == 12, g1.need)
  check("L1 margin 15 fires", fires(g1))
  local h11, b11 = tile(0, 0, 70), tile(0, 0)  -- 70*0.15 = 10.5
  local g1b = G.take_cover_calm_gate(REFUEL, info(0, DEAD, 0), h11, b11, dmargin(h11, b11))
  check("L1 margin 10.5 < 12 does not fire", not fires(g1b), g1b.margin)
  local g1c = G.take_cover_calm_gate(NOREFUEL, info(0, DEAD, 0), h11, b11, dmargin(h11, b11))
  check("L1 no refuel row: need 8, fires", g1c.need == 8 and fires(g1c))
  local g2 = G.take_cover_calm_gate(REFUEL, info(3, IN, 0), h11, b11, dmargin(h11, b11))
  check("L2 need 8 (today), fires", g2.need == 8 and fires(g2) and not g2.block)
end

print("7. knob off = the old gate")
do
  local saved = C.TAKE_COVER_CALM_LEVELS
  C.TAKE_COVER_CALM_LEVELS = false
  local here, best = tile(0, 2), tile(0, 0)
  local dm = dmargin(here, best)
  local g = G.take_cover_calm_gate(REFUEL, info(0, IN, 0), here, best, dm)
  check("margin = danger_margin", g.margin == dm)
  check("need = MIN_DANGER_MARGIN", g.need == C.TAKE_COVER_MIN_DANGER_MARGIN)
  check("not blocked, no why", not g.block and g.why == nil)
  check("t=5347 fires as before", fires(g))
  C.TAKE_COVER_CALM_LEVELS = saved
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
