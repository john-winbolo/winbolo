-- =========================================================================
-- test_blitz_commander_join_blocker.lua -- C.BLITZ_COMMANDER_JOIN_BLOCKER
-- (Andrew Dec 8 2026): a blitz commander plans its standoff as a solo take
-- (no blocker search). When the first soldier joins, the commander does
-- not plan its standoff again, "but it can nudge the same amount as
-- soldiers do to get a better blocker if it wants": once per blitz, only
-- the blocker search (pilltake_v2.sfb) at the standoff it has, with its
-- carried pills (attack.lua M.blitz_cmdr_join_blocker, pt2_attack
-- .cmdr_join_search / cmdr_join_commit).
-- Stand-ins: build_inp gives a small inp, the evaluator's sfb is counted
-- and returns a set answer; finish() (the real one) makes the scan result.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_blitz_commander_join_blocker.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.get_terrain = _G.get_terrain or function() return 4 end
_G.cpf_estimate_cost = _G.cpf_estimate_cost or function() return 5 end
local LOG = {}
_G.print2 = function(s) LOG[#LOG + 1] = s end
package.loaded["print2"] = setmetatable({}, { __call = function(_, s) LOG[#LOG + 1] = s end })
_G._PRINT2_ENABLED = true

local C  = require("constants")
local U  = require("util")
U.ttype      = function() return 4 end
U.ttype_peek = function() return 4 end
local A  = require("attack")
local PA = require("pt2_attack")
local PV = require("pilltake_v2")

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
local function find_log(pat)
  for _, s in ipairs(LOG) do if s:find(pat) then return s end end
  return nil
end

print("1. knob")
check("HELM: BLITZ_COMMANDER_JOIN_BLOCKER true", C.BLITZ_COMMANDER_JOIN_BLOCKER == true)
check("MAST preset: false", C.PRESETS.mast.BLITZ_COMMANDER_JOIN_BLOCKER == false)
check("KEEL preset: false", C.PRESETS.keel.BLITZ_COMMANDER_JOIN_BLOCKER == false)
local PR = require("pool_render")
local listed = false
for _, n in ipairs(PR.C_NAMES or {}) do if n == "BLITZ_COMMANDER_JOIN_BLOCKER" then listed = true end end
check("listed in pool_render C_NAMES", listed)
check("the soldiers' nudge: up to 2 degrees each side", PV._SFB_MAX_DEG == 2, PV._SFB_MAX_DEG)

-- the plain world for the gates
C.PILLTAKE_V2_EVALUATOR = true
C.PT2_STANDOFF_FIRST_BLOCKER = true
C.BLITZ_BLOCKER_PILL = false
C.BLOCKER_MIN_LANE_BRAD = 0
C.BLITZ_SPOT_RECHECK = false
C.BLITZ_REJECT_NO_SAFE_SPOT = false

local PMX, PMY = 128, 113
local R, DEG = 7.0, 180          -- the plan's standoff: due south of the pill
local function ring(deg, r)
  local rd = math.rad(deg)
  return PMX + 0.5 + math.sin(rd) * (r or R), PMY + 0.5 - math.cos(rd) * (r or R)
end
local SX, SY = ring(DEG)

-- the evaluator's sfb stand-in: counts, keeps what it was given, and
-- answers with ANSWER (a point at ANSWER_DEG with a pill drop) or none
local calls, seen = 0, nil
local ANSWER_DEG = nil
local function sfb_stub(inp, res, now)
  calls = calls + 1
  seen = { deg = res.best.deg, radius = res.best.radius, cx = res.best.cx, cy = res.best.cy,
           npb = inp.sfb_npb, carried = inp.sfb_carried }
  local L = { tried = { string.format("%.0f:x", res.best.deg) }, std_deg = res.best.deg }
  if not ANSWER_DEG then L.why = "none"; return res, L end
  local cx, cy = ring(ANSWER_DEG)
  local f = { safe = true, deg = ANSWER_DEG, radius = R, cx = cx, cy = cy,
              mx = math.floor(cx), my = math.floor(cy), kills = 1, blk = 1, aim_idx = 1,
              have = 1, need = 1, rays = {}, chain = {},
              plan = { { mx = PMX, my = PMY + 2, kind = "pill" } } }
  local r2 = {}
  for k, v in pairs(res) do r2[k] = v end
  r2.best = f
  L.pick, L.blk, L.why = ANSWER_DEG, { mx = PMX, my = PMY + 2 }, "ok"
  return r2, L
end

local Apill = { mx = PMX, my = PMY, health = 8, owner = "enemy" }
PA.build_inp = function(state, goal, info, world, pill, no_builder, npb, radius, now)
  return { _pt2_ev = { sfb = sfb_stub }, A = Apill, num_pill_blockers = npb,
           carried_pills = info.carried_pills or 0, blitz2 = PA.is_blitz2(goal) or nil,
           radius = radius, tank_wx = info.tankx, tank_wy = info.tanky,
           ticks_per_score = 1, travel_band_ticks = 0, ids = {} }
end

local function world()
  return { pills = { [2] = Apill }, pill_at = {}, bases = {}, base_at = {}, tanks = {} }
end
local function info(carried)
  return { player_number = 1, armour = 40, shells = 28, trees = 20, carried_pills = carried or 1,
           tankx = PMX * 256 + 128, tanky = (PMY + 12) * 256, man_status = C.LGM_INTANK }
end
-- a commander's take, planned solo (sfb_src.blitz2 false), now 2+ tanks
local function cmdr_goal(sub)
  local best = { safe = true, deg = DEG, radius = R, cx = SX, cy = SY, kills = 1 }
  local plan_scan = { pt2 = true, best = { cx = SX, cy = SY, mx = math.floor(SX), my = math.floor(SY),
                                           deg = DEG, best_aim_idx = 1, aims = {} } }
  return {
    kind = "attack_pill", target_id = 2, mx = PMX, my = PMY, substate = sub or "approach",
    _blitz = true, _blitz_cmdr = true, _blitz_started = true, _pt2_blitz2 = true, _is_ppt = true,
    standoff_fx = SX, standoff_fy = SY, standoff_mx = math.floor(SX), standoff_my = math.floor(SY),
    approach_fx = SX, approach_fy = SY + 2.25,
    _shield_scan = plan_scan,
    _pt2 = { tick = 100, sfb_src = { radius = R, blitz2 = false, best = best } },
  }
end
local function fresh()
  calls, seen, ANSWER_DEG = 0, nil, nil
  for k in pairs(LOG) do LOG[k] = nil end
end
local function bearing_of(fx, fy)
  return math.deg(math.atan2(fx - (PMX + 0.5), -(fy - (PMY + 0.5)))) % 360
end

print("2. a solo commander: no search")
fresh()
local g = cmdr_goal()
g._pt2_blitz2 = nil
local st = { goal = g, tick = 200 }
check("solo: none", A.blitz_cmdr_join_blocker(st, world(), info(), g, 200) == "none")
check("solo: no search", calls == 0, calls)
check("solo: standoff unchanged", g.standoff_fx == SX and g.standoff_fy == SY)
check("solo: no PT2_SFB line", find_log("PT2_SFB") == nil)

print("3. a soldier joins: one search at the kept standoff, a point within 2 degrees")
fresh()
ANSWER_DEG = DEG + 1
g = cmdr_goal()
st = { goal = g, tick = 200 }
local old_pt2, old_scan = g._pt2, g._shield_scan
local r = A.blitz_cmdr_join_blocker(st, world(), info(1), g, 200)
check("join: adopt", r == "adopt", r)
check("join: one search", calls == 1, calls)
check("join: searched at the plan's bearing", seen and math.abs(seen.deg - DEG) < 1e-9, seen and seen.deg)
check("join: searched on the plan's ring", seen and math.abs(seen.radius - R) < 1e-9, seen and seen.radius)
check("join: with the carried pills", seen and seen.npb == 1 and seen.carried == 1,
      seen and (tostring(seen.npb) .. "/" .. tostring(seen.carried)))
local nb = bearing_of(g.standoff_fx, g.standoff_fy)
check("join: new point within 2 degrees", math.abs(((nb - DEG + 180) % 360) - 180) <= 2 + 1e-6, nb)
check("join: new point on the same ring",
      math.abs(math.sqrt((g.standoff_fx - PMX - 0.5) ^ 2 + (g.standoff_fy - PMY - 0.5) ^ 2) - R) < 1e-6)
check("join: a new plan (goal._pt2)", g._pt2 ~= old_pt2 and g._pt2 ~= nil)
check("join: new scan result", g._shield_scan ~= old_scan and g._shield_scan.pt2 == true)
local pots = g._shield_scan.best.aims[g._shield_scan.best.best_aim_idx].potential_blockers
check("join: the plan holds the pill drop", pots and pots[1] and pots[1].pt2_kind == "pill")
check("join: the new plan is marked as a 2+ tank plan", g._pt2.sfb_src and g._pt2.sfb_src.blitz2 == true)
if HAS_PRINT2 then
  check("join: PT2_SFB why=commander_join res=ok", find_log("PT2_SFB.*why=commander_join res=ok") ~= nil)
  check("join: adopt line", find_log("why=commander_join.*%-> adopt") ~= nil)
end
check("join: still approach", g.substate == "approach")
-- once per blitz
r = A.blitz_cmdr_join_blocker(st, world(), info(1), g, 201)
check("join: runs once (second tick none)", r == "none" and calls == 1, r .. " " .. calls)

print("4. none found: the standoff and plan stay")
fresh()
g = cmdr_goal()
st = { goal = g, tick = 200 }
old_pt2, old_scan = g._pt2, g._shield_scan
local oax, oay = g.approach_fx, g.approach_fy
r = A.blitz_cmdr_join_blocker(st, world(), info(1), g, 200)
check("none: keep", r == "keep", r)
check("none: one search", calls == 1, calls)
check("none: standoff unchanged", g.standoff_fx == SX and g.standoff_fy == SY)
check("none: approach unchanged", g.approach_fx == oax and g.approach_fy == oay)
check("none: plan unchanged", g._pt2 == old_pt2 and g._shield_scan == old_scan)
check("none: no take reset", g.substate == "approach" and g.kind == "attack_pill")
if HAS_PRINT2 then
  check("none: PT2_SFB why=commander_join res=none", find_log("PT2_SFB.*why=commander_join res=none") ~= nil)
end
r = A.blitz_cmdr_join_blocker(st, world(), info(1), g, 201)
check("none: runs once", r == "none" and calls == 1)

print("5. knob off: unchanged")
fresh()
ANSWER_DEG = DEG + 1
C.BLITZ_COMMANDER_JOIN_BLOCKER = false
g = cmdr_goal()
st = { goal = g, tick = 200 }
old_pt2 = g._pt2
r = A.blitz_cmdr_join_blocker(st, world(), info(1), g, 200)
check("off: none", r == "none" and calls == 0, r)
check("off: plan unchanged", g._pt2 == old_pt2 and g.standoff_fx == SX)
C.BLITZ_COMMANDER_JOIN_BLOCKER = true
-- PT2_STANDOFF_FIRST_BLOCKER off (MAST, KEEL): no search either
C.PT2_STANDOFF_FIRST_BLOCKER = false
r = A.blitz_cmdr_join_blocker(st, world(), info(1), g, 200)
check("sfb off: none", r == "none" and calls == 0, r)
C.PT2_STANDOFF_FIRST_BLOCKER = true

print("6. after the charge starts: no search")
fresh()
ANSWER_DEG = DEG + 1
for _, sub in ipairs({ "aim", "build_walls", "gather_trees", "plan_position" }) do
  g = cmdr_goal(sub)
  r = A.blitz_cmdr_join_blocker({ goal = g }, world(), info(1), g, 200)
  check("substate " .. sub .. ": none", r == "none")
end
g = cmdr_goal("blitz_wait")
g._blitz_committed = true
r = A.blitz_cmdr_join_blocker({ goal = g }, world(), info(1), g, 200)
check("GO sent (committed): none", r == "none")
g = cmdr_goal()
g._blitz_cmdr = nil
r = A.blitz_cmdr_join_blocker({ goal = g }, world(), info(1), g, 200)
check("a soldier: none", r == "none")
check("no search in any of them", calls == 0, calls)

print("7. plan made as a 2+ tank take, or no pill carried: no search")
fresh()
ANSWER_DEG = DEG + 1
g = cmdr_goal()
g._pt2.sfb_src.blitz2 = true
r = A.blitz_cmdr_join_blocker({ goal = g }, world(), info(1), g, 200)
check("planned blitz2: keep, no search", r == "keep" and calls == 0, r)
g = cmdr_goal()
r = A.blitz_cmdr_join_blocker({ goal = g }, world(), info(0), g, 200)
check("no pill: keep, no search", r == "keep" and calls == 0, r)
if HAS_PRINT2 then
  check("no pill: log res=no_pills", find_log("why=commander_join.*res=no_pills") ~= nil)
end

print("8. moved point unsafe: keep")
fresh()
ANSWER_DEG = DEG - 2
local real_unsafe = A.blitz_moved_spot_unsafe
local asked = nil
A.blitz_moved_spot_unsafe = function(state, world, goal, tag, src, ofx, ofy, nfx, nfy)
  asked = { tag = tag, src = src, nfx = nfx, nfy = nfy }
  return true
end
g = cmdr_goal()
old_pt2 = g._pt2
r = A.blitz_cmdr_join_blocker({ goal = g }, world(), info(1), g, 200)
check("unsafe: keep", r == "keep", r)
check("unsafe: the moved-spot test saw the new point",
      asked and asked.tag == "BLITZ_MOVED_SPOT_UNSAFE" and asked.src == "commander_join")
check("unsafe: standoff and plan unchanged", g.standoff_fx == SX and g._pt2 == old_pt2)
-- same point (offset 0): no moved-spot test
fresh()
ANSWER_DEG = DEG
asked = nil
g = cmdr_goal()
r = A.blitz_cmdr_join_blocker({ goal = g }, world(), info(1), g, 200)
check("same point: adopt the pill plan with no moved-spot test", r == "adopt" and asked == nil, r)
check("same point: standoff kept", math.abs(g.standoff_fx - SX) < 1e-9 and math.abs(g.standoff_fy - SY) < 1e-9)
A.blitz_moved_spot_unsafe = real_unsafe

print("9. parked in blitz_wait: adopt goes back to approach")
fresh()
ANSWER_DEG = DEG + 2
g = cmdr_goal("blitz_wait")
g._blitz_ready_since = 150
st = { goal = g, squad_blitz_in_position = true }
r = A.blitz_cmdr_join_blocker(st, world(), info(1), g, 200)
check("blitz_wait: adopt", r == "adopt", r)
check("blitz_wait: back to approach", g.substate == "approach")
check("blitz_wait: ready handshake starts again", g._blitz_ready_since == nil and st.squad_blitz_in_position == nil)

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
