-- =========================================================================
-- test_shoot_pill_abort_fix.lua -- standalone unit tests (2026-12-06) for
-- C.SHOOT_PILL_ABORT_FIX (attack.lua update_shot_accounting and
-- shot_path_obstacle_count).
--
-- The case: debug session 20261206_014555_1_shakedown_bcb, player 0,
-- t=10072. Tank at (112,111) shoots pill #8 at (107,106), hp 15, with 15
-- shells. A tree stands at (109,108). Three of our shells are in the air:
--   fired 10046: one step from the tree; it clears the tree at 10073.
--   fired 10059, 10072: they fly on and hit the pill at 10110 and 10123.
-- The old count said "obstacles=1 hp=15 needed=16 have=15 inflight=0" and
-- dropped the take.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_shoot_pill_abort_fix.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C   = require("constants")
local U   = require("util")
local cpf = require("cpathfinder")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

-- ── The map: one tree (or wall) at (109,108) ────────────────────────────
local terrain = {}
local function sq(mx, my) return my * 256 + mx end
local saved_ttype = U.ttype
U.ttype = function(mx, my) return terrain[sq(mx, my)] or C.T_GRASS end

-- ── Shell walks, as square lists (cpf_simulate_shot's shape) ─────────────
local function walk(list)
  local t = {}
  for i, p in ipairs(list) do t[i] = { mx = p[1], my = p[2], k = i } end
  return t
end
-- Each shot is told apart by its tank_fx (the 1st arg of simulate_shot_angle).
local WALKS = {
  [1] = walk({ {110,108}, {109,108}, {108,107}, {107,106} }),            -- fired 10046
  [2] = walk({ {111,110}, {110,109}, {109,108}, {108,107}, {107,106} }), -- fired 10059
  [3] = walk({ {112,111}, {111,110}, {110,109}, {109,108}, {108,107}, {107,106} }), -- 10072
}
local TANK_FX, TANK_FY = 28841, 28634
local saved_ssa = cpf.simulate_shot_angle
cpf.simulate_shot_angle = function(ox)
  if ox == TANK_FX then return WALKS[3] end
  return WALKS[ox]
end
cpf.SHOT_TANK = cpf.SHOT_TANK or 0

local A  = require("attack")
local ST = require("shot_tracker")
local saved_qr, saved_kl = C.QUICK_REPAIR_ON_TAKE, C.PT2_FINISH_CAPTURE_LOCK
local saved_fix = C.SHOOT_PILL_ABORT_FIX
C.QUICK_REPAIR_ON_TAKE   = false
C.PT2_FINISH_CAPTURE_LOCK = false

local NOW = 10072
local function shot(id, fire_tick, status)
  return { fire_tick = fire_tick, fire_fx = TANK_FX, fire_fy = TANK_FY,
           step_x = -21, step_y = -24, status = status or "in_flight",
           tank_fx = (id == 3) and TANK_FX or id, tank_fy = TANK_FY, angle = 226,
           dead_fx = 0, dead_fy = 0 }
end
local function scene()
  ST.shots = { shot(1, 10046), shot(2, 10059), shot(3, 10072) }
end

local world = { pills = {}, pill_at = {} }
local info  = { tankx = TANK_FX, tanky = TANK_FY, tank_angle = 226, shells = 15 }
local PILL_HP = 15

-- The shell check in shoot_pill, as attack.lua makes it.
local function decide(goal)
  local clear = (goal._clear_hits_tick == NOW) and goal._clear_hits or nil
  local obs, why, reached, raw = A._shot_path_obstacle_count(
    info, goal, world, nil, nil, nil, nil, true, clear)
  local needed = obs + PILL_HP
  local avail  = info.shells + (goal._on_target_in_flight or 0)
  return avail < needed, obs, raw, needed, avail, reached
end

local saved_shots = ST.shots

print("SHOOT_PILL_ABORT_FIX: the t=10072 case, tree at (109,108)")
terrain[sq(109,108)] = C.T_FOREST

-- Knob off: the old numbers from the log.
C.SHOOT_PILL_ABORT_FIX = false
scene()
local g0 = { kind = "attack_pill", mx = 107, my = 106, _attack_start_tick = 10019 }
A._update_shot_accounting(g0, world, NOW)
local ab0, obs0, _, need0, avail0 = decide(g0)
check("off: inflight=0 (every shell stops at the tree)", g0._on_target_in_flight == 0, g0._on_target_in_flight)
check("off: obstacles=1", obs0 == 1, obs0)
check("off: needed=16 have=15 -> abort (the bug)", ab0 and need0 == 16 and avail0 == 15,
      string.format("abort=%s need=%d avail=%d", tostring(ab0), need0, avail0))
check("off: no credit table", g0._clear_hits == nil, tostring(g0._clear_hits))

-- Knob on: the 10046 shell clears the tree, the other two count.
C.SHOOT_PILL_ABORT_FIX = true
scene()
local g1 = { kind = "attack_pill", mx = 107, my = 106, _attack_start_tick = 10019 }
A._update_shot_accounting(g1, world, NOW)
local ab1, obs1, raw1, need1, avail1, reached1 = decide(g1)
check("on: inflight=2 (shells fired 10059 and 10072)", g1._on_target_in_flight == 2, g1._on_target_in_flight)
check("on: old in-flight count kept for the log = 0", g1._on_target_in_flight_raw == 0, g1._on_target_in_flight_raw)
check("on: the 10046 shell lands on the tree", g1._clear_hits and g1._clear_hits[sq(109,108)] == 1,
      g1._clear_hits and g1._clear_hits[sq(109,108)])
check("on: obstacles=0, old count 1", obs1 == 0 and raw1 == 1, string.format("%d old %d", obs1, raw1))
check("on: the shot still reaches the pill", reached1 == true, reached1)
check("on: needed=15 avail=17 -> keep the take", (not ab1) and need1 == 15 and avail1 == 17,
      string.format("abort=%s need=%d avail=%d", tostring(ab1), need1, avail1))

-- A credit table from another tick is not used.
g1._clear_hits_tick = NOW - 1
local _, obs_stale = decide(g1)
check("on: a stale credit table is ignored", obs_stale == 1, obs_stale)

-- Only the shell that hits the tree is used up: one shell in the air.
ST.shots = { shot(3, 10072) }
local g2 = { kind = "attack_pill", mx = 107, my = 106, _attack_start_tick = 10019 }
A._update_shot_accounting(g2, world, NOW)
local _, obs2 = decide(g2)
check("on: one shell: it clears the tree, 0 in flight to the pill",
      g2._on_target_in_flight == 0 and obs2 == 0,
      string.format("inflight=%d obs=%d", g2._on_target_in_flight, obs2))

-- A dead shell gives no credit (its hit is already on the map).
ST.shots = { shot(1, 10046, "dead"), shot(2, 10059) }
local g3 = { kind = "attack_pill", mx = 107, my = 106, _attack_start_tick = 10019 }
A._update_shot_accounting(g3, world, NOW)
local _, obs3 = decide(g3)
check("on: a dead shell gives no credit; the next shell takes the tree",
      g3._on_target_in_flight == 0 and obs3 == 0 and g3._clear_hits[sq(109,108)] == 1,
      string.format("inflight=%d obs=%d", g3._on_target_in_flight, obs3))

print("SHOOT_PILL_ABORT_FIX: a wall at (109,108) needs 5 hits")
terrain[sq(109,108)] = C.T_BUILDING
scene()
local g4 = { kind = "attack_pill", mx = 107, my = 106, _attack_start_tick = 10019 }
A._update_shot_accounting(g4, world, NOW)
local _, obs4, raw4 = decide(g4)
check("wall: all 3 shells land on it, none reach the pill", g4._on_target_in_flight == 0, g4._on_target_in_flight)
check("wall: 5 - 3 = 2 shots left, old count 5", obs4 == 2 and raw4 == 5, string.format("%d old %d", obs4, raw4))

-- Shells fired before the attack started give no credit (as before).
scene()
local g5 = { kind = "attack_pill", mx = 107, my = 106, _attack_start_tick = 10070 }
A._update_shot_accounting(g5, world, NOW)
check("wall: only shells from this attack count",
      g5._clear_hits[sq(109,108)] == 1, g5._clear_hits[sq(109,108)])

ST.shots = saved_shots
cpf.simulate_shot_angle = saved_ssa
U.ttype = saved_ttype
C.QUICK_REPAIR_ON_TAKE, C.PT2_FINISH_CAPTURE_LOCK = saved_qr, saved_kl
C.SHOOT_PILL_ABORT_FIX = saved_fix

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
