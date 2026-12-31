-- =========================================================================
-- test_pt2_dbl_need_blocker.lua -- standalone unit tests (2026-12-18) for
-- C.PT2_DBL_NEED_BLOCKER. Andrew: "A double take needs a blocker. If
-- there's no blocker built, or no blocker used from a wall or ally pill
-- already placed, it should abort." And: "Dropping the build was the right
-- call. The wrong call is doing a double take with no blocker."
--
-- The case: hvm20 g29 part 4, HELM bot1, chain 8-9 (pill #8 (123,130),
-- pill #9 (122,130)), plan: a carried pill drop and a wall, both dropped for
-- the builder's safety (PT2_START shield_wall ... -> skip), then the double
-- take fired with no blocker (t=17281 BUILD_WALLS 0 BUILT -> aim).
--
--   1. knobs: on by default, off in KEEL and MAST, in pool_render C_NAMES.
--   2. pt2_attack.dbl_no_blocker, plain rule (v2 cannot judge the spot):
--      double take, no blocker built, none existing -> abort (+ log line);
--      one planned blocker built (wall, or the pill drop) -> goes on;
--      an existing wall / ally pill blocker the plan uses, no builds -> on;
--      an existing blocker that is gone now -> abort;
--      a boat on the ray is no blocker -> abort;
--      single take, no builds -> goes on as before;
--      a blitz, CHARGE NOW, a chain past its first pill -> goes on;
--      knob off -> old behaviour (goes on).
--   2b. per pill (v2's rays at the firing spot, PA.dbl_judge stubbed):
--      the g29 case (#8 link cover, #9 and #7 bare) -> abort, both named;
--      #9's blocker up but #7 (off the chain) bare -> abort, #7 named;
--      each pill blocked (cover, link, shot dies short) -> goes on;
--      v2 cannot judge -> the plain rule.
--   3. start_now_check (start while building): a double take with no
--      blocker does not start early; with one blocker it starts; a single
--      take starts as before; knob off starts as before.
--   4. source checks: attack.lua calls the check at the end of build_walls
--      and on the skip-build route to aim, and aborts with
--      blocked_line_replan (the PT2_WALLS_MISSING pattern).
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_pt2_dbl_need_blocker.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end },
  { __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })
_G.print2 = _G.print2 or function() end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end

if math.atan2 then
  local _a1, _a2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _a1(y) else return _a2(y, x) end end
end

local C   = require("constants")
local DEFAULT_ON = C.PT2_DBL_NEED_BLOCKER
local U   = require("util")
local cpf = require("cpathfinder")
local PA  = require("pt2_attack")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

-- ── The map (hvm20 g29 squares) ─────────────────────────────────────────
local terrain = {}
local function sq(mx, my) return my * 256 + mx end
U.ttype      = function(mx, my) return terrain[sq(mx, my)] or C.T_GRASS end
U.ttype_peek = U.ttype
U.base_tile_stops_tank_shell = function() return false end
cpf.lgm_travel_ticks_map = function(omx, omy, mx, my)
  return (math.abs(omx - mx) + math.abs(omy - my)) * 16
end

local DROP = { mx = 119, my = 128, kind = "empty", pt2_kind = "pill" }   -- carried pill drop
local WALL = { mx = 116, my = 126, kind = "empty", pt2_kind = "wall" }
local EX_WALL = { mx = 120, my = 129, kind = "wall_full" }
local EX_PILL = { mx = 121, my = 127, kind = "friendly_pill" }
local EX_BOAT = { mx = 118, my = 127, kind = "boat" }

local function world_of(pills)
  local w = { pills = pills or {}, pill_at = {}, bases = {}, base_at = {} }
  for id, p in pairs(w.pills) do
    local k = sq(p.mx, p.my)
    w.pill_at[k] = w.pill_at[k] or {}
    w.pill_at[k][#w.pill_at[k] + 1] = { pill = p, id = id }
  end
  return w
end

-- A v2 take goal as finish() + to_scan_result leave it: goal._pt2 is the
-- chain, goal._shield_scan the scan result (planned squares in
-- potential_blockers, existing ones in blockers).
local function mk(o)
  o = o or {}
  local aim = { potential_blockers = o.pots or { DROP, WALL }, blockers = o.existing or {} }
  local g = {
    kind = "attack_pill", mx = 123, my = 130, target_id = 8, substate = "build_walls",
    _is_ppt = true, _blitz = o.blitz, _charge_now = o.charge_now,
    _pt2 = { pills = { "8", "9" }, ids = { 8, 9 }, step = o.step or 1,
             kills = o.kills or 2, mode = (o.kills or 2) >= 2 and "HOLD" or "SINGLE",
             need = 10, have = 0, safe = true,
             start = o.start },
    _shield_scan = { best = { best_aim_idx = 6, aims = { [6] = aim } } },
  }
  if o.list then g._wall_build_list = o.list end
  return g
end

local function reset(on)
  C.PT2_DBL_NEED_BLOCKER = on
  _G.BRAIN_DEBUG_MODE = true
  for k in pairs(terrain) do terrain[k] = nil end
  for i = #LOG, 1, -1 do LOG[i] = nil end
end
local function logged(pat)
  for _, l in ipairs(LOG) do if l:find(pat) then return l end end
  return nil
end

-- ── 1. knobs ─────────────────────────────────────────────────────────────
print("1. knobs")
check("PT2_DBL_NEED_BLOCKER on by default", DEFAULT_ON == true, DEFAULT_ON)
check("off in KEEL", C.PRESETS.keel.PT2_DBL_NEED_BLOCKER == false, C.PRESETS.keel.PT2_DBL_NEED_BLOCKER)
check("off in MAST", C.PRESETS.mast.PT2_DBL_NEED_BLOCKER == false, C.PRESETS.mast.PT2_DBL_NEED_BLOCKER)
do
  local PR = require("pool_render")
  local found, sorted = false, true
  for i, n in ipairs(PR.C_NAMES) do
    if n == "PT2_DBL_NEED_BLOCKER" then found = true end
    if i > 1 and PR.C_NAMES[i - 1] > n then sorted = false end
  end
  check("in pool_render C_NAMES", found)
  check("C_NAMES still sorted", sorted)
end

-- ── 2. dbl_no_blocker ────────────────────────────────────────────────────
print("2. dbl_no_blocker")
do
  reset(true)
  local w = world_of({})
  -- the case: both builds dropped, nothing standing
  local g = mk({ list = { DROP, WALL } })
  local r = PA.dbl_no_blocker(g, w, 17281, "build_walls_end", "abort: ban angle, plan again")
  check("double take, 0/2 built, none existing: abort", r ~= nil and r.built == 0 and r.n == 2, r)
  local l = logged("PT2_DBL_NO_BLOCKER")
  check("log line", l and l:find("t=17281 chain=8%-9 kills=2 plain%(no_info%) built=0/2 existing=0/0 where=build_walls_end %-> abort") ~= nil, l)

  -- no build queue yet: the scan's plan is read
  reset(true)
  r = PA.dbl_no_blocker(mk(), w, 100, "skip_build_walls", "abort")
  check("no queue yet (skip build route): the scan's plan, abort", r ~= nil and r.n == 2, r and r.n)

  -- one planned wall up
  reset(true)
  terrain[sq(WALL.mx, WALL.my)] = C.T_BUILDING
  r = PA.dbl_no_blocker(mk({ list = { DROP, WALL } }), w, 100, "build_walls_end", "abort")
  check("one planned wall built: goes on", r == nil, r)
  check("  no log", logged("PT2_DBL_NO_BLOCKER") == nil)
  reset(true)
  terrain[sq(WALL.mx, WALL.my)] = C.T_HALFBUILD
  r = PA.dbl_no_blocker(mk({ list = { DROP, WALL } }), w, 100, "build_walls_end", "abort")
  check("a half-built planned wall counts: goes on", r == nil, r)

  -- the carried pill dropped on its square
  reset(true)
  local wp = world_of({ [20] = { mx = DROP.mx, my = DROP.my, health = 15, owner = "friendly" } })
  r = PA.dbl_no_blocker(mk({ list = { DROP, WALL } }), wp, 100, "build_walls_end", "abort")
  check("the planned pill drop is down: goes on", r == nil, r)
  -- a weak own pill (under 5 health) gives no cover
  local wp2 = world_of({ [20] = { mx = DROP.mx, my = DROP.my, health = 3, owner = "friendly" } })
  r = PA.dbl_no_blocker(mk({ list = { DROP, WALL } }), wp2, 100, "build_walls_end", "abort")
  check("a 3-health pill on the drop square is no blocker: abort", r ~= nil, r)

  -- existing blockers the plan uses, no builds
  reset(true)
  terrain[sq(EX_WALL.mx, EX_WALL.my)] = C.T_BUILDING
  r = PA.dbl_no_blocker(mk({ list = { DROP, WALL }, existing = { EX_WALL } }), w, 100, "build_walls_end", "abort")
  check("existing wall blocker, no builds: goes on", r == nil, r)
  reset(true)
  local wa = world_of({ [3] = { mx = EX_PILL.mx, my = EX_PILL.my, health = 15, owner = "allied" } })
  r = PA.dbl_no_blocker(mk({ list = { DROP, WALL }, existing = { EX_PILL } }), wa, 100, "build_walls_end", "abort")
  check("existing ally pill blocker, no builds: goes on", r == nil, r)
  reset(true)
  r = PA.dbl_no_blocker(mk({ list = { DROP, WALL }, existing = { EX_WALL } }), w, 100, "build_walls_end", "abort")
  check("existing wall gone since the plan: abort", r ~= nil, r)
  reset(true)
  terrain[sq(EX_BOAT.mx, EX_BOAT.my)] = C.T_BOAT
  r = PA.dbl_no_blocker(mk({ list = { DROP, WALL }, existing = { EX_BOAT } }), w, 100, "build_walls_end", "abort")
  check("a boat on the ray is no blocker: abort", r ~= nil, r)
  -- a plan with no builds and an existing blocker
  reset(true)
  terrain[sq(EX_WALL.mx, EX_WALL.my)] = C.T_BUILDING
  r = PA.dbl_no_blocker(mk({ pots = {}, existing = { EX_WALL } }), w, 100, "skip_build_walls", "abort")
  check("no planned builds, existing wall: goes on", r == nil, r)
  reset(true)
  r = PA.dbl_no_blocker(mk({ pots = {} }), w, 100, "skip_build_walls", "abort")
  check("no planned builds, nothing standing: abort", r ~= nil, r)

  -- not a double take / exempt takes
  reset(true)
  r = PA.dbl_no_blocker(mk({ kills = 1, list = { DROP, WALL } }), w, 100, "build_walls_end", "abort")
  check("single take, no builds: goes on as before", r == nil, r)
  r = PA.dbl_no_blocker(mk({ blitz = true, list = { DROP, WALL } }), w, 100, "build_walls_end", "abort")
  check("blitz: goes on (its own rules)", r == nil, r)
  r = PA.dbl_no_blocker(mk({ charge_now = true, list = { DROP, WALL } }), w, 100, "build_walls_end", "abort")
  check("CHARGE NOW: goes on", r == nil, r)
  r = PA.dbl_no_blocker(mk({ step = 2, list = { DROP, WALL } }), w, 100, "build_walls_end", "abort")
  check("chain past its first pill: goes on", r == nil, r)
  local g0 = mk({ list = { DROP, WALL } }); g0._pt2 = nil
  check("no v2 plan: goes on", PA.dbl_no_blocker(g0, w, 100, "x", "abort") == nil)

  -- knob off
  reset(false)
  r = PA.dbl_no_blocker(mk({ list = { DROP, WALL } }), w, 100, "build_walls_end", "abort")
  check("knob off: old behaviour (goes on)", r == nil, r)
  check("  knob off: no log", logged("PT2_DBL_NO_BLOCKER") == nil)
end

-- ── 2b. per pill: v2's rays at the firing spot ──────────────────────────
-- PA.dbl_judge is v2's judge on the map now; here it is stubbed with the
-- rays v2 gives at the g29 spot (117.75,126.17): #8 (123,130) behind #9
-- (link cover), #9 (122,130) on the chain's end, #7 (113,127) off the chain.
print("2b. per pill")
do
  local P8 = { mx = 123, my = 130 }
  local P9 = { mx = 122, my = 130 }
  local P7 = { mx = 113, my = 127 }
  local inp = { ids = { [P8] = 8, [P9] = 9, [P7] = 7 } }
  local real = PA.dbl_judge
  local rays
  PA.dbl_judge = function() return { rays = rays }, inp end
  local info = { armour = 40, man_status = C.LGM_INTANK, player_number = 1 }
  local function ray(X, o)
    o = o or {}
    return { X = X, hit = o.hit or "tank", cover = o.cover or 0, link_cover = o.link or false, ok = o.ok or false }
  end
  local w = world_of({})

  reset(true)
  rays = { ray(P8, { link = true, ok = true }), ray(P9), ray(P7) }
  local r = PA.dbl_no_blocker(mk({ list = { DROP, WALL } }), w, 17281, "build_walls_end", "abort: ban angle, plan again", {}, info)
  check("g29 case: #9 and #7 bare: abort", r ~= nil and r.mode == "per_pill" and #r.unblocked == 2, r and table.concat(r.unblocked, ","))
  local l = logged("PT2_DBL_NO_BLOCKER")
  check("  log names the bare pills and #8's link", l and l:find("chain=8%-9 kills=2 unblocked=#9,#7 blocked=#8%(link%) where=build_walls_end %-> abort") ~= nil, l)

  reset(true)
  rays = { ray(P8, { link = true, ok = true }), ray(P9, { cover = 1 }), ray(P7) }
  r = PA.dbl_no_blocker(mk({ list = { DROP, WALL } }), w, 100, "build_walls_end", "abort", {}, info)
  check("one blocker up (#9) but #7 bare: abort", r ~= nil and #r.unblocked == 1 and r.unblocked[1] == "#7", r and table.concat(r.unblocked, ","))
  l = logged("PT2_DBL_NO_BLOCKER")
  check("  log: unblocked=#7 blocked=#8(link),#9(cover=1)", l and l:find("unblocked=#7 blocked=#8%(link%),#9%(cover=1%)") ~= nil, l)

  reset(true)
  rays = { ray(P8, { link = true, ok = true }), ray(P9, { cover = 1 }), ray(P7, { cover = 1 }) }
  r = PA.dbl_no_blocker(mk({ list = { DROP, WALL } }), w, 100, "build_walls_end", "abort", {}, info)
  check("each pill has its blocker: goes on", r == nil, r)
  check("  no log", logged("PT2_DBL_NO_BLOCKER") == nil)

  reset(true)
  rays = { ray(P8, { link = true, ok = true }), ray(P9, { cover = 2, ok = true }), ray(P7, { hit = "reach", ok = true }) }
  r = PA.dbl_no_blocker(mk({ list = { DROP, WALL } }), w, 100, "build_walls_end", "abort", {}, info)
  check("#7's shot dies short of the spot: goes on", r == nil, r)

  reset(true)
  rays = { ray(P8), ray(P9, { cover = 1 }) }
  r = PA.dbl_no_blocker(mk({ list = { DROP, WALL } }), w, 100, "build_walls_end", "abort", {}, info)
  check("the first chain pill bare (no link cover): abort", r ~= nil and r.unblocked[1] == "#8", r and r.unblocked[1])

  -- a planned wall up does not help a pill whose ray it is not on
  reset(true)
  terrain[sq(WALL.mx, WALL.my)] = C.T_BUILDING
  rays = { ray(P8, { link = true, ok = true }), ray(P9), ray(P7, { cover = 1 }) }
  r = PA.dbl_no_blocker(mk({ list = { DROP, WALL } }), w, 100, "build_walls_end", "abort", {}, info)
  check("#7's wall up, #9 bare: abort (the plain rule would go on)", r ~= nil and r.unblocked[1] == "#9", r)

  -- the judge's chain is cut now (no link cover), the plan's chain is 8-9
  -- and #8's ray links to #9: still #8's link
  reset(true)
  rays = { ray(P8), ray(P9, { cover = 1 }), ray(P7, { cover = 1 }) }
  rays[1].link = P9
  r = PA.dbl_no_blocker(mk({ list = { DROP, WALL } }), w, 100, "build_walls_end", "abort", {}, info)
  check("judge chain cut, #8 links to #9 (the plan's chain): goes on", r == nil, r and table.concat(r.unblocked, ","))

  reset(false)
  rays = { ray(P8), ray(P9), ray(P7) }
  r = PA.dbl_no_blocker(mk({ list = { DROP, WALL } }), w, 100, "build_walls_end", "abort", {}, info)
  check("knob off: goes on", r == nil, r)

  -- v2 cannot judge the spot: the plain rule
  reset(true)
  PA.dbl_judge = function() return nil, "A_OUT_OF_RANGE" end
  r = PA.dbl_no_blocker(mk({ list = { DROP, WALL } }), w, 100, "build_walls_end", "abort", {}, info)
  check("no judge: plain rule, abort", r ~= nil and r.mode == "plain", r and r.mode)
  check("  log says why", logged("plain%(A_OUT_OF_RANGE%)") ~= nil, LOG[1])
  PA.dbl_judge = real
end

-- ── 3. start while building ──────────────────────────────────────────────
print("3. start_now_check")
do
  local info = { armour = 40, tankx = 117 * 256 + 192, tanky = 126 * 256 + 43,
                 man_status = C.LGM_INTANK, player_number = 1 }
  local function sg(o)
    o = o or {}
    o.start = { ok = true, pills = {} }
    o.list = o.list or { WALL, { mx = 115, my = 127, kind = "empty", pt2_kind = "wall" } }
    return mk(o)
  end
  local list2 = { WALL, { mx = 115, my = 127, kind = "empty", pt2_kind = "wall" } }
  local w = world_of({})
  local real = PA.dbl_judge
  PA.dbl_judge = function() return nil, "stub" end
  reset(true)
  local g = sg()
  local r = PA.start_now_check(g, w, info, 1000, list2, {})
  check("double take, no blocker: no early start", r == false, r)
  check("  no background walls", g._pt2_bg == nil, g._pt2_bg)
  check("  log says wait", (logged("where=start_while_building %-> wait") ~= nil), LOG[1])
  reset(true)
  terrain[sq(WALL.mx, WALL.my)] = C.T_BUILDING
  g = sg()
  r = PA.start_now_check(g, w, info, 1000, list2, {})
  check("double take, one wall up: starts while building", r == true, r)
  reset(true)
  g = sg({ kills = 1 })
  r = PA.start_now_check(g, w, info, 1000, list2, {})
  check("single take, no blocker: starts as before", r == true, r)
  reset(false)
  g = sg()
  r = PA.start_now_check(g, w, info, 1000, list2, {})
  check("knob off: starts as before", r == true, r)
  -- per pill: one wall up but #7 bare: no early start
  reset(true)
  terrain[sq(WALL.mx, WALL.my)] = C.T_BUILDING
  local P7 = { mx = 113, my = 127 }
  PA.dbl_judge = function() return { rays = { { X = P7, hit = "tank", cover = 0 } } }, { ids = { [P7] = 7 } } end
  g = sg()
  r = PA.start_now_check(g, w, info, 1000, list2, {})
  check("per pill: a wall up but #7 bare: no early start", r == false, r)
  check("  log names #7", logged("unblocked=#7 .*where=start_while_building %-> wait") ~= nil, LOG[1])
  PA.dbl_judge = real
end

-- ── 4. source checks (attack.lua) ────────────────────────────────────────
print("4. source checks")
do
  local f = io.open("attack.lua", "r")
  local src = f:read("*a"); f:close()
  local a = src:find('PA.dbl_no_blocker(goal, world, now, "build_walls_end"', 1, true)
  local miss = src:find("PT2_WALLS_MISSING t=%d", 1, true)
  local charge = src:find("-- CHARGE NOW: stop building; what stands is the shield.", 1, true)
  check("build_walls end calls the check", a ~= nil)
  check("  after the PT2_WALLS_MISSING branch, before the move to aim", a and miss and charge and miss < a and a < charge)
  local body = a and src:sub(a, a + 700) or ""
  check("  aborts with blocked_line_replan", body:find("blocked_line_replan(state, goal, pmx, pmy, now)", 1, true) ~= nil)
  check("  gives up with clear_attack_goal", body:find("clear_attack_goal(state, \"pill take v2: double take with no blocker\")", 1, true) ~= nil)
  local s = src:find('dbl_no_blocker(goal, world, now, "skip_build_walls"', 1, true)
  local aim = s and src:find('goal.substate = "aim"', s, true)
  check("skip-build route calls the check before aim", s ~= nil and aim ~= nil and aim - s < 1200)
  check("  not for a decoy take", s and src:sub(s - 200, s):find("hd_no_blockers", 1, true) ~= nil)
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
