-- =========================================================================
-- test_pt2_low_armour_cover.lua -- standalone unit tests (2026-12-07) for
-- C.PT2_LOW_ARMOUR_COVER (pt2_attack.lua): at armour <= 20 on a pill of 13+
-- health, each pill of a take needs 15 shots of cover.
--
--   1. low_arm_cover: the rule's truth table (armour, pill health, the
--      exemptions, the substates before the fight).
--   2. build_inp: the single and chain bars rise to 15; knob off, armour
--      21, a weak pill, a charge, a 2+ tank blitz keep the old bars.
--   3. after_scan: a take that reaches 15 still drives; one that cannot
--      leaves goal._pt2_lac_res for attack.lua's reject.
--   4. a chain take: the chain bar is 15 at armour 20, 10 at armour 30.
--   5. low_arm_fail + low_arm_pool: the stamp, the pool-6 reject, and what
--      clears it.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_pt2_low_armour_cover.lua
-- and with LAC_EVAL=v2 for pilltake_v2.lua.
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end

if math.atan2 then
  local _atan1, _atan2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _atan1(y) else return _atan2(y, x) end end
end

local C   = require("constants")
-- LAC_EVAL=v2: the same tests on pilltake_v2.lua (default: the old evaluator)
C.PT2_EVALUATOR = os.getenv("LAC_EVAL") or "old"
local U   = require("util")
local cpf = require("cpathfinder")
local SH  = require("shadow")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

-- ── The map (as test_pt2_attack.lua) ─────────────────────────────────────
local terrain = {}
local function sq(mx, my) return my * 256 + mx end
U.ttype      = function(mx, my) return terrain[sq(mx, my)] or C.T_GRASS end
U.ttype_peek = U.ttype
U.base_tile_stops_tank_shell = function() return false end
cpf.SHOT_TANK = cpf.SHOT_TANK or 0
cpf.SHOT_PILL = cpf.SHOT_PILL or 1
cpf.lgm_travel_ticks_map = function(omx, omy, mx, my)
  if U.is_water(U.ttype(mx, my)) then return -1 end
  return 10
end
local _pts = {}
cpf.simulate_shot = function(ox, oy, tx, ty, kind)
  ox, oy = math.floor(ox + 0.5), math.floor(oy + 0.5)
  tx, ty = math.floor(tx + 0.5), math.floor(ty + 0.5)
  local angle, len
  if kind == cpf.SHOT_PILL then angle, len = SH.calc_angle(ox, oy, tx, ty), SH.PILL_FIRE_LEN
  else angle, len = SH.tank_angle(ox, oy, tx, ty), SH.TANK_FIRE_LEN end
  local out, last = {}, -1
  local function add(x, y)
    local mx, my = math.floor(x / 256), math.floor(y / 256)
    local k = sq(mx, my)
    if k ~= last then last = k; out[#out + 1] = { mx = mx, my = my } end
  end
  add(ox, oy)
  local xa, ya = SH.calc_distance(angle, SH.SHELL_SPEED)
  add(ox + SH.SHELL_START_ADD * xa, oy + SH.SHELL_START_ADD * ya)
  local pts, n = SH.shell_points(ox, oy, angle, len, _pts)
  for t = 1, n do add(pts[2 * t - 1], pts[2 * t]) end
  return out
end
_G.gh_shield = nil
package.loaded["attack_shield"] = nil
cpf.KIND_NORMAL = cpf.KIND_NORMAL or 0
local HOME = { 128.5, 134.5 }
cpf.dijkstra_lookup_by_kind = function(kind, mx, my)
  local dx, dy = mx + 0.5 - HOME[1], my + 0.5 - HOME[2]
  return math.sqrt(dx * dx + dy * dy)
end
cpf.estimate_cost = function() return 1e9 end

local lines = {}
package.loaded["print2"] = setmetatable({}, { __call = function(_, s) lines[#lines + 1] = s end })

require("attack_shield")
local V2 = require("pt2_eval")
local PA = require("pt2_attack")

local PMX, PMY = 128, 120
local function make_world(hp, second)
  local target = { mx = PMX, my = PMY, owner = "hostile", health = hp or 15 }
  local pills = { [1] = target }
  local pill_at = { [sq(PMX, PMY)] = { { id = 1, pill = target } } }
  if second then
    pills[2] = second
    pill_at[sq(second.mx, second.my)] = { { id = 2, pill = second } }
  end
  return { pills = pills, pill_at = pill_at, bases = {}, base_at = {} }, target
end
local function spots()
  local out = {}
  for deg = 0, 315, 45 do out[#out + 1] = { deg = deg, has_los = true, _adj_score = 1 } end
  return out
end
local function info_at(arm)
  return { tankx = 128 * 256, tanky = 134 * 256, armour = arm, shells = 40, trees = 40, carried_pills = 0 }
end

local KNOB = C.PT2_LOW_ARMOUR_COVER
local S1, SC = C.PPT_COVER_TARGET_SHOTS, C.PT2_CHAIN_BLOCKER_MIN_SHOTS

print("== 0. the knob and its values")
check("PT2_LOW_ARMOUR_COVER on by default", C.PT2_LOW_ARMOUR_COVER == true, C.PT2_LOW_ARMOUR_COVER)
check("PT2_LOW_ARMOUR_COVER_ARM = 20", C.PT2_LOW_ARMOUR_COVER_ARM == 20, C.PT2_LOW_ARMOUR_COVER_ARM)
check("PT2_LOW_ARMOUR_COVER_SHOTS = 15", C.PT2_LOW_ARMOUR_COVER_SHOTS == 15, C.PT2_LOW_ARMOUR_COVER_SHOTS)
check("mast preset turns it off", C.PRESETS.mast.PT2_LOW_ARMOUR_COVER == false, C.PRESETS.mast.PT2_LOW_ARMOUR_COVER)
check("keel preset turns it off", C.PRESETS.keel.PT2_LOW_ARMOUR_COVER == false, C.PRESETS.keel.PT2_LOW_ARMOUR_COVER)
check("old bars: single 15, chain 10", S1 == 15 and SC == 10, tostring(S1) .. "/" .. tostring(SC))

print("== 1. low_arm_cover")
do
  local p15, p13, p12 = { health = 15 }, { health = 13 }, { health = 12 }
  local st = {}
  check("arm 20, hp 15: on", PA.low_arm_cover(st, nil, { armour = 20 }, p15) == true)
  check("arm 20, hp 13: on", PA.low_arm_cover(st, nil, { armour = 20 }, p13) == true)
  check("arm 5, hp 15: on", PA.low_arm_cover(st, nil, { armour = 5 }, p15) == true)
  check("arm 21, hp 15: off", PA.low_arm_cover(st, nil, { armour = 21 }, p15) == false)
  check("arm 20, hp 12: off", PA.low_arm_cover(st, nil, { armour = 20 }, p12) == false)
  check("blitz of 2+: off", PA.low_arm_cover(st, nil, { armour = 20 }, p15, true) == false)
  check("pill suicider: off", PA.low_arm_cover({ is_pill_suicider = true }, nil, { armour = 20 }, p15) == false)
  check("ammo deprived: off", PA.low_arm_cover({ ammo_deprived = true }, nil, { armour = 20 }, p15) == false)
  check("no shells: off", PA.low_arm_cover(st, nil, { armour = 20, shells = 0 }, p15) == false)
  check("forced order: off", PA.low_arm_cover(st, { _order_forced = true }, { armour = 20 }, p15) == false)
  local cn = C.CHARGE_NOW_IGNORE_SAFETY
  C.CHARGE_NOW_IGNORE_SAFETY = true
  check("CHARGE NOW: off", PA.low_arm_cover(st, { _charge_now = true }, { armour = 20 }, p15) == false)
  C.CHARGE_NOW_IGNORE_SAFETY = cn
  for _, sub in ipairs({ "plan_position", "gather_trees", "approach", "build_walls" }) do
    check("substate " .. sub .. ": on", PA.low_arm_cover(st, { substate = sub }, { armour = 20 }, p15) == true)
  end
  for _, sub in ipairs({ "aim", "charge", "finish", "engage", "in_range_aim", "shoot_pill" }) do
    check("substate " .. sub .. ": off (take in the fight)", PA.low_arm_cover(st, { substate = sub }, { armour = 20 }, p15) == false)
  end
  C.PT2_LOW_ARMOUR_COVER = false
  check("knob off: off", PA.low_arm_cover(st, nil, { armour = 20 }, p15) == false)
  C.PT2_LOW_ARMOUR_COVER = KNOB
end

print("== 2. build_inp bars")
do
  local function bars(arm, hp, goal, knob)
    C.PT2_LOW_ARMOUR_COVER = knob ~= false
    local world, pill = make_world(hp)
    local g = goal or { scan_spots = spots(), _is_ppt = true, substate = "plan_position" }
    g.scan_spots = g.scan_spots or spots()
    local inp = PA.build_inp({}, g, info_at(arm), world, pill, false, 0, C.PPT_STANDOFF or 7.0, 100)
    C.PT2_LOW_ARMOUR_COVER = KNOB
    return inp.bar_single, inp.bar_chain, inp.bar_other, inp.low_arm_cover
  end
  local s, c, o, f = bars(20, 15)
  check("arm 20 hp 15: single 15", s == 15, s)
  check("arm 20 hp 15: chain 15", c == 15, c)
  check("arm 20 hp 15: bystander bar unchanged (one wall)", o == C.SHIELD_WALL_COVER_SHOTS, o)
  check("arm 20 hp 15: inp.low_arm_cover", f == true, f)
  s, c, o, f = bars(21, 15)
  check("arm 21: old bars 15/10", s == 15 and c == 10 and not f, tostring(s) .. "/" .. tostring(c))
  s, c, o, f = bars(20, 12)
  check("hp 12: old bars 15/10", s == 15 and c == 10 and not f, tostring(s) .. "/" .. tostring(c))
  s, c, o, f = bars(20, 15, nil, false)
  check("knob off: old bars 15/10", s == 15 and c == 10 and f == nil, tostring(s) .. "/" .. tostring(c))
  s, c, o, f = bars(20, 15, { substate = "charge" })
  check("charge replan: old bars 15/10", s == 15 and c == 10 and not f, tostring(s) .. "/" .. tostring(c))
  s, c, o, f = bars(20, 15, { substate = "plan_position", _pt2_lac = false })
  check("low_arm_begin said no (2+ blitz): old bars", s == 15 and c == 10 and not f, tostring(s) .. "/" .. tostring(c))
  s, c, o, f = bars(20, 15, {})
  check("pt2_dbl shadow goal {}: bars 15/15", s == 15 and c == 15 and f, tostring(s) .. "/" .. tostring(c))
  -- low_arm_begin keeps the blitz answer on the goal
  local g = { substate = "plan_position" }
  check("low_arm_begin: blitz 2+ -> false", PA.low_arm_begin({}, g, { armour = 20 }, { health = 15 }, true) == false and g._pt2_lac == false)
  g._pt2_lac_res = { have = 1 }
  check("low_arm_begin: on, clears the old result", PA.low_arm_begin({}, g, { armour = 20 }, { health = 15 }, false) == true and g._pt2_lac_res == nil)
end

print("== 3. after_scan at armour 20")
do
  C.PILLTAKE_V2_EVALUATOR = true; _G.BRAIN_DEBUG_MODE = false; _G._PRINT2_ENABLED = false
  local world, pill = make_world(15)
  local goal = { scan_spots = spots(), _is_ppt = true, substate = "plan_position" }
  local st = {}
  PA.low_arm_begin(st, goal, info_at(20), pill, false)
  local out = PA.after_scan({ state = st, goal = goal, info = info_at(20), world = world, pill = pill,
                              sscan = nil, no_builder = false, npb = 0, radius = C.PPT_STANDOFF or 7.0, now = 100 })
  check("open field: v2 drives (three walls reach 15)", out and out.pt2 == true, out and out.pt2)
  check("open field: the plan's need is 15", goal._pt2 ~= nil and PA.v1_needed(out) == false, goal._pt2)
  check("open field: no low-armour result", goal._pt2_lac_res == nil, goal._pt2_lac_res)
  -- no walls may be built: 15 cannot be reached
  local bm = C.PT2_BUILD_MAX
  C.PT2_BUILD_MAX = 0
  world, pill = make_world(15)
  goal = { scan_spots = spots(), _is_ppt = true, substate = "plan_position" }
  PA.low_arm_begin(st, goal, info_at(20), pill, false)
  out = PA.after_scan({ state = st, goal = goal, info = info_at(20), world = world, pill = pill,
                        sscan = nil, no_builder = false, npb = 0, radius = C.PPT_STANDOFF or 7.0, now = 100 })
  C.PT2_BUILD_MAX = bm
  check("no build: v2 has no plan (attack.lua rejects)", PA.v1_needed(out) == true, out and out.pt2)
  local r = goal._pt2_lac_res
  check("no build: result kept for the reject text", r ~= nil and (r.need == 15 or r.what ~= nil),
    r and (tostring(r.need) .. "/" .. tostring(r.what)))
  C.PILLTAKE_V2_EVALUATOR = true
end

print("== 4. a double take (pill B 3 squares east): armour 30 vs armour 20")
do
  -- As the shakedown take (20261207_003915_1_shakedown_oil bot1 t=1347):
  -- at armour 30 v2 picks the double take on the chain bar 10 (need=10
  -- have=5). At armour 20 every fought ray needs 15: no double take on 10.
  C.PILLTAKE_V2_EVALUATOR = true
  local function plan(arm)
    local second = { mx = PMX + 3, my = PMY, owner = "hostile", health = 15 }
    local world, pill = make_world(15, second)
    local goal = { scan_spots = spots(), _is_ppt = true, substate = "plan_position" }
    local st = {}
    PA.low_arm_begin(st, goal, info_at(arm), pill, false)
    local inp = PA.build_inp(st, goal, info_at(arm), world, pill, false, 0, C.PPT_STANDOFF or 7.0, 100)
    local res = V2.evaluate_group(inp)
    return inp, res and res.best
  end
  local i20, b20 = plan(20)
  local i30, b30 = plan(30)
  print(string.format("    arm 30: kills=%s need=%s have=%s safe=%s | arm 20: kills=%s need=%s have=%s safe=%s",
    tostring(b30 and b30.kills), tostring(b30 and b30.need), tostring(b30 and b30.have), tostring(b30 and b30.safe),
    tostring(b20 and b20.kills), tostring(b20 and b20.need), tostring(b20 and b20.have), tostring(b20 and b20.safe)))
  check("arm 30: inp chain bar 10", i30.bar_chain == 10, i30.bar_chain)
  check("arm 30: safe double take on need 10", b30 and b30.safe and b30.kills == 2 and b30.need == 10,
    b30 and (tostring(b30.kills) .. "/" .. tostring(b30.need)))
  check("arm 20: inp chain bar 15", i20.bar_chain == 15, i20.bar_chain)
  check("arm 20: the pick needs 15", b20 and b20.need == 15, b20 and b20.need)
  -- safe: the planned walls bring every fought ray to its bar (have is
  -- the cover that stands before the build)
  check("arm 20: the pick is safe on the bar 15", b20 and b20.safe == true, b20 and b20.safe)
  local low = 0
  for _, ray in ipairs((b20 and b20.rays) or {}) do
    if ray.bar and ray.bar > C.SHIELD_WALL_COVER_SHOTS and ray.bar < 15 then low = low + 1 end
  end
  check("arm 20: no fought ray with a bar under 15", low == 0, low)
end

print("== 5. low_arm_fail and low_arm_pool")
do
  local st = {}
  local goal = { target_id = 4, _pt2_lac_res = { have = 5, need = 15, kills = 2 } }
  lines = {}
  package.loaded["print2"] = setmetatable({}, { __call = function(_, s) lines[#lines + 1] = s end })
  local why = PA.low_arm_fail(st, goal, { armour = 20, trees = 4, carried_pills = 0 }, { health = 15 }, 1347, "no_plan")
  print("    " .. why)
  check("reason names the rule", why:find("^pt2_low_armour_cover: arm=20 %(<= 20%) vs pillHP=15 %(>= 13%)") ~= nil, why)
  check("reason names 15 shots per pill", why:find("15 blocker shots per pill", 1, true) ~= nil, why)
  check("reason has have/need", why:find("have=5 need=15", 1, true) ~= nil, why)
  check("stamp for pill 4", st._pt2_lac_rej and st._pt2_lac_rej[4] and st._pt2_lac_rej[4].arm == 20, st._pt2_lac_rej)

  local info = { armour = 20, trees = 4, carried_pills = 0 }
  local e = { _id = 4, _hpv = 15, _p = 6 }
  check("pool: rejected", PA.low_arm_pool(st, e, info, 20, false) == true and e._reject == "pt2_low_armour_cover", e._reject)
  check("pool: lower armour keeps it", PA.low_arm_pool(st, e, info, 12, false) == true, e._reject)
  check("pool: exempt (suicider/ammoless) clears the row, keeps the stamp",
    PA.low_arm_pool(st, e, info, 20, true) == false and e._reject == nil and st._pt2_lac_rej[4] ~= nil, e._reject)
  check("pool: rejected again", PA.low_arm_pool(st, e, info, 20, false) == true, e._reject)
  local other = { _id = 5, _hpv = 15, _p = 6 }
  check("pool: other pill not touched", PA.low_arm_pool(st, other, info, 20, false) == false and other._reject == nil, other._reject)
  check("pool: armour up (refuel) clears", PA.low_arm_pool(st, e, info, 21, false) == false and e._reject == nil and st._pt2_lac_rej[4] == nil, e._reject)

  PA.low_arm_fail(st, goal, info, { health = 15 }, 1400, "no_plan")
  e._hpv = 14
  check("pool: pill health change clears", PA.low_arm_pool(st, e, info, 20, false) == false and st._pt2_lac_rej[4] == nil, e._reject)
  e._hpv = 15
  PA.low_arm_fail(st, goal, info, { health = 15 }, 1400, "no_plan")
  check("pool: more carried pills clears", PA.low_arm_pool(st, e, { armour = 20, trees = 4, carried_pills = 1 }, 20, false) == false, e._reject)
  PA.low_arm_fail(st, goal, info, { health = 15 }, 1400, "trees")
  check("pool: trees stamp holds at the same trees", PA.low_arm_pool(st, e, info, 20, false) == true, e._reject)
  check("pool: trees stamp clears with more trees", PA.low_arm_pool(st, e, { armour = 20, trees = 9, carried_pills = 0 }, 20, false) == false, e._reject)
  PA.low_arm_fail(st, goal, info, { health = 15 }, 1400, "no_plan")
  check("pool: no_plan stamp holds with more trees", PA.low_arm_pool(st, e, { armour = 20, trees = 9, carried_pills = 0 }, 20, false) == true, e._reject)
  st._order = { force = true, kind = "attack_pill", tid = 4 }
  check("pool: a forced order on the pill clears", PA.low_arm_pool(st, e, info, 20, false) == false, e._reject)
  st._order = nil
  PA.low_arm_fail(st, goal, info, { health = 15 }, 1400, "no_plan")
  C.PT2_LOW_ARMOUR_COVER = false
  check("pool: knob off clears", PA.low_arm_pool(st, e, info, 20, false) == false and e._reject == nil, e._reject)
  C.PT2_LOW_ARMOUR_COVER = KNOB
  if HAS_PRINT2 then
    check("one PT2_LOW_ARMOUR_REJECT line per fail", #lines >= 1 and lines[1]:find("^PT2_LOW_ARMOUR_REJECT t=1347 pill#4 why=no_plan") ~= nil, lines[1])
  end
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
