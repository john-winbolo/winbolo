-- =========================================================================
-- test_util_reserve_team_view.lua: standalone unit tests (2026-12-10) for
-- C.UTIL_RESERVE_TEAM_VIEW (place_pending.team_util, the PLACE_HOLD_UTIL
-- guard in goals.lua, builder.spare_pill_panic, place_line.prep) and the
-- PP.targets_label utility field with C.PP_UTIL_PER_PILLS on.
-- Recorded case: scenario util_reserve_place, debug session
-- 20261210_120846_1_final_util_reser_602c6c: 12 team pills (target 2),
-- p0 carried 2 and p1 carried 1; p1 placed at t=1447, p0 at t=1450, and
-- the team ended at utility 1.
--   1. knob: on by default, off in KEEL and MAST.
--   2. team_util: an ally's 2nd carried pill, its builder trip ("P", not
--      "PD"), its place goal from a lower player number count as placed;
--      a higher number's goal, a dead tank, an ally with 1 and no claim do
--      not; injected pending pills leave the total; never below own carry.
--   3. eval scan, the recorded layout: p1 (carry 1) holds (PLACE_HOLD_UTIL),
--      p0 (carry 2) does not; knob off: p1 does not hold.
--   4. spare pill panic with PP_UTIL_PER_PILLS = 8: panic only while team
--      utility > target.
--   5. place_line.prep: lone pill skip uses the team view.
--   6. targets_label: "u=N" with a total, "u=n/8" without, share when off.
-- No engine: influence is a stub, terrain is road.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_util_reserve_team_view.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end },
  { __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })
_G.print2 = function(s) LOG[#LOG + 1] = tostring(s) end

local C      = require("constants")
local DEFAULT_ON = C.UTIL_RESERVE_TEAM_VIEW
C.PP_UTIL_PER_PILLS = 8
local U      = require("util")
local cpf    = require("cpathfinder")
local threat = require("threat")
local PP     = require("pill_portfolio")
local danger = require("danger")
local squad  = require("squad")
local AS     = require("ally_state")
local G      = require("goals")
local PPD    = require("place_pending")
local PL     = require("place_line")
local B      = require("builder")
local PF     = require("pathfinder")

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

-- ── Engine stand-ins ─────────────────────────────────────────────────────
cpf.influence_at   = function(x, y) return (x < 100) and -10 or 10 end
cpf.smart_cost_dij_only = function() return 10 end
U.is_placeable     = function(x, y, world)
  local k = y * C.MAP_W + x
  if world.base_at and world.base_at[k] then return false end
  local l = world.pill_at and world.pill_at[k]
  return not (l and #l > 0)
end
U.los_coverage     = function() return 0 end
U.ttype            = function() return 4 end
U.ttype_peek       = function() return 4 end
threat.at          = function() return 0 end
threat.coverage_at = function() return 0 end
threat.pill_at     = function() return 0 end
danger.should_panic_build = function() return false, 0, "test" end
squad.blitz_shot_lines = function() return nil end
PF.wall_hp_between = function() return 0 end
_G.cpf_dijkstra_lookup_by_kind = function() return 20 end
_G.cpf_estimate_tank_travel_ticks = function() return 50 end
_G.KIND_NORMAL = 0
_G.cpf_lgm_travel_ticks_map = function() return 10 end

C.BLITZ_NO_BUILD_ACTIVE    = false
C.PLACE_PILL_MAN_PATH_SAFE = false
C.PLACE_PILL_BEHIND_ONLY   = false
C.STRATEGIC_PLACE_MIN_SCORE       = -1e9
C.STRATEGIC_PLACE_MIN_SCORE_FLOOR = -1e9
C.FOCUS_SPIKE_ENABLED   = false
C.FRONT_NEAR_RADIUS_PLACE = 0
C.PLACE_FRONT_NEED_TARGET = false
C.PLACE_FRONT_FALLBACK    = false
PP.set_targets(0.20, 0.50, 0.30, 0, "default")

local NOW = 1000
local function reset_allies() AS.init() end
local function log_has(pat)
  for _, l in ipairs(LOG) do if l:find(pat, 1, true) then return l end end
  return nil
end
local function info_at(mx, my, pn, carried, objs)
  return { tankx = mx * 256 + 128, tanky = my * 256 + 128,
           carried_pills = carried or 1, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, shells = 40, trees = 40, mines = 0, player_number = pn,
           objects = objs or {} }
end

-- The recorded layout: 9 placed team pills in a ring round (140,127), a
-- friendly base, p0's 2 carried pills (#10, #11) and p1's 1 (#12).
local RING = { { 0, -9 }, { 7, -6 }, { 10, 1 }, { 7, 8 }, { 0, 10 },
               { -7, 8 }, { -10, 1 }, { -7, -6 }, { -4, -13 } }
local function layout()
  local W = { pills = {}, pill_at = {}, bases = {}, base_at = {}, tick = NOW }
  local b = { mx = 126, my = 117, owner = "friendly", armour = 90 }
  W.bases[1] = b
  W.base_at[117 * C.MAP_W + 126] = b
  for i, d in ipairs(RING) do
    local p = { mx = 140 + d[1], my = 127 + d[2], owner = "friendly", health = 15, in_tank = false }
    W.pills[i] = p
    local k = p.my * C.MAP_W + p.mx
    W.pill_at[k] = { { id = i, pill = p } }
  end
  for id = 10, 12 do
    W.pills[id] = { mx = 0, my = 0, owner = "friendly", health = 15, in_tank = true }
  end
  return W
end

-- ── 1. knobs ─────────────────────────────────────────────────────────────
print("1. knobs")
check("UTIL_RESERVE_TEAM_VIEW default true", DEFAULT_ON == true, DEFAULT_ON)
check("KEEL off", C.PRESETS.keel.UTIL_RESERVE_TEAM_VIEW == false)
check("MAST off", C.PRESETS.mast.UTIL_RESERVE_TEAM_VIEW == false)
C.UTIL_RESERVE_TEAM_VIEW = true

-- ── 2. team_util ─────────────────────────────────────────────────────────
print("2. team_util")
do
  local W = { pills = {} }
  local st = { tick = NOW, tank_dead_at = {} }
  local function tu(pn, carry, util, total)
    return PPD.team_util(st, W, info_at(140, 127, pn, carry), util, total, NOW)
  end
  reset_allies()
  AS.set_info(0, NOW, { carry = "10,11", lgmd = "-" })
  local u, t, going = tu(1, 1, 3, 12)
  check("ally with 2: its 2nd counts as placed (util 3 -> 2)", u == 2 and t == 12 and going == 1,
        string.format("%d %d %d", u, t, going))
  reset_allies()
  AS.set_info(1, NOW, { carry = "12", lgmd = "-" })
  u, t, going = tu(0, 2, 3, 12)
  check("ally with 1, no claim: nothing (util 3)", u == 3 and going == 0, u)
  AS.set_info(1, NOW, { carry = "12", lgmd = "7A750010P" })
  u, t, going = tu(0, 2, 3, 12)
  check("ally builder trip P: 1 going", u == 2 and going == 1, u)
  AS.set_info(1, NOW, { carry = "12", lgmd = "7A750010PD" })
  u = tu(0, 2, 3, 12)
  check("ally builder dead PD: nothing", u == 3, u)
  AS.set_info(1, NOW, { carry = "12", lgmd = "-", goal = "place_pill_strategic", mx = "122", my = "117" })
  u = tu(0, 2, 3, 12)
  check("goal claim from a higher number: nothing", u == 3, u)
  reset_allies()
  AS.set_info(0, NOW, { carry = "10", lgmd = "-", goal = "place_pill_strategic", mx = "122", my = "117" })
  u = tu(1, 1, 3, 12)
  check("goal claim from a lower number: 1 going", u == 2, u)
  AS.set_info(0, NOW, { carry = "10,11", lgmd = "7A750010P" })
  u = tu(1, 1, 3, 12)
  check("ally with 2 and a trip: 1 going, not 2", u == 2, u)
  AS.set_info(0, NOW, { carry = "10,11,13", lgmd = "-" })
  u = tu(1, 1, 4, 13)
  check("ally with 3: 2 going", u == 2, u)
  st.tank_dead_at[0] = NOW + 1
  u = tu(1, 1, 4, 13)
  check("dead ally tank: nothing", u == 4, u)
  st.tank_dead_at[0] = nil
  u = tu(1, 1, 1, 13)
  check("never below our own carry", u == 1, u)
  W._ppv = { { id = -1, k = 0 } }
  u, t = tu(1, 1, 4, 13)
  check("an injected pending pill leaves the total", t == 12, t)
  W._ppv = nil
  C.UTIL_RESERVE_TEAM_VIEW = false
  u, t, going = tu(1, 1, 4, 13)
  check("knob off: as given", u == 4 and t == 13 and going == 0, u)
  C.UTIL_RESERVE_TEAM_VIEW = true
end

-- ── 3. eval scan, the recorded layout ────────────────────────────────────
print("3. eval scan: PLACE_HOLD_UTIL")
local eval_pps
do
  local i = 1
  while true do
    local n, v = debug.getupvalue(G.score_place_tile, i)
    if not n then break end
    if n == "eval_place_pill_strategic" then eval_pps = v end
    i = i + 1
  end
end
check("eval_place_pill_strategic reachable", eval_pps ~= nil)
local function run(W, info)
  for k in pairs(LOG) do LOG[k] = nil end
  local s = { tick = NOW, perc = { enemy_tanks = {} }, tank_dead_at = {} }
  local tmx, tmy = math.floor(info.tankx / 256), math.floor(info.tanky / 256)
  local ok, res = pcall(eval_pps, s, W, info, tmx, tmy, false, 40, nil)
  if not ok then print("    error: " .. tostring(res)) end
  return ok and res or nil
end
if eval_pps then
  -- p1, carrying 1, sees p0 carrying 2.
  reset_allies()
  AS.set_info(0, NOW, { carry = "10,11", lgmd = "-" })
  run(layout(), info_at(143, 127, 1, 1))
  local h = log_has("PLACE_HOLD_UTIL")
  if HAS_PRINT2 then
    check("p1 (carry 1): holds, p0's 2nd pill is the surplus", h ~= nil, h)
    check("  util 2 <= reserve 2, team view in the line",
          h and h:find("util=2 <= reserve=2", 1, true) and h:find("allies placing 1, total 12", 1, true)
            and h:find("/u=2 (", 1, true), h)
  end
  C.UTIL_RESERVE_TEAM_VIEW = false
  run(layout(), info_at(143, 127, 1, 1))
  check("knob off: p1 does not hold (util 3 > 2)", log_has("PLACE_HOLD_UTIL") == nil, log_has("PLACE_HOLD_UTIL"))
  C.UTIL_RESERVE_TEAM_VIEW = true
  -- p0, carrying 2, sees p1 carrying 1 (no claim): util 3 > 2, no hold.
  reset_allies()
  AS.set_info(1, NOW, { carry = "12", lgmd = "-" })
  run(layout(), info_at(137, 127, 0, 2))
  check("p0 (carry 2): does not hold", log_has("PLACE_HOLD_UTIL") == nil, log_has("PLACE_HOLD_UTIL"))
  -- p0 sees p1's builder out with its pill: util 2, but the 2-carry bypass.
  AS.set_info(1, NOW, { carry = "12", lgmd = "7A750010P" })
  run(layout(), info_at(137, 127, 0, 2))
  check("p0 (carry 2), p1 placing: bypass, no hold", log_has("PLACE_HOLD_UTIL") == nil, log_has("PLACE_HOLD_UTIL"))
  -- After p0's pill is down: p0 carries 1, p1 carries 1, 10 placed.
  reset_allies()
  AS.set_info(0, NOW, { carry = "11", lgmd = "-" })
  local W = layout()
  W.pills[10].in_tank = false; W.pills[10].mx, W.pills[10].my = 136, 114
  run(W, info_at(143, 127, 1, 1))
  if HAS_PRINT2 then
    check("after the one placement: p1 holds (util 2)", log_has("PLACE_HOLD_UTIL") ~= nil)
  end
end
reset_allies()

-- ── 4. spare pill panic ──────────────────────────────────────────────────
print("4. spare pill panic, PP_UTIL_PER_PILLS = 8")
do
  local PANIC = C.PANIC_BUILD_SPARE_PILL
  C.PANIC_BUILD_SPARE_PILL = true
  local function world(n_placed, n_tank)
    local W = { pills = { [4] = { mx = 144, my = 119, health = 15, owner = "hostile" } },
                bases = {}, pill_at = {}, base_at = {} }
    for i = 1, n_placed do
      W.pills[100 + i] = { mx = 120 + i, my = 140, health = 15, owner = "friendly" }
    end
    for i = 1, n_tank do
      W.pills[200 + i] = { in_tank = true, owner = (i == 1) and "friendly" or "allied" }
    end
    return W
  end
  local function soldier()
    return { kind = "attack_pill", mx = 144, my = 119, target_id = 4,
             substate = "blitz_wait", _blitz = true, _blitz_committed = true }
  end
  local function spare(W)
    for k in pairs(LOG) do LOG[k] = nil end
    local st = { tick = 26919, squad_role = "s", squad_cmdr = 1, builder = {},
                 perc = { enemy_tanks = {} }, tank_dead_at = {} }
    local ok, err = pcall(B.set_mode, st, W, info_at(139, 127, 0, 1), soldier())
    if not ok then print("    set_mode error: " .. tostring(err)) end
    return st.builder
  end
  reset_allies()
  -- 8 placed + 2 in tanks = 10, target 2, util 2: hold.
  local b = spare(world(8, 2))
  check("util 2 = target 2: pill held", b.mode == "suppressed", b.mode)
  -- 8 placed + 3 in tanks = 11, target 2, util 3: surplus, panic build.
  b = spare(world(8, 3))
  check("util 3 > target 2: panic build", b.mode == "place_pill", b.mode)
  -- The ally (p1) carries 2 of them: its 2nd will go down, util 2: hold.
  AS.set_info(1, 26919, { carry = "202,203", lgmd = "-" })   -- the set_mode tick
  b = spare(world(8, 3))
  check("ally's 2nd pill counted as placed: held", b.mode == "suppressed", b.mode)
  reset_allies()
  C.UTIL_RESERVE_TEAM_VIEW = false
  b = spare(world(8, 3))
  check("knob off: held (old: target ~= 0)", b.mode == "suppressed", b.mode)
  C.UTIL_RESERVE_TEAM_VIEW = true
  C.PANIC_BUILD_SPARE_PILL = PANIC
end

-- ── 5. place_line.prep ───────────────────────────────────────────────────
print("5. place_line lone pill skip")
do
  reset_allies()
  local W = layout()   -- 9 placed + 3 in tanks = 12, target 2
  local st = { tick = NOW }
  for k in pairs(LOG) do LOG[k] = nil end
  AS.set_info(0, NOW, { carry = "10,11", lgmd = "-" })
  PL.prep(st, W, info_at(143, 127, 1, 1), 143, 127, 6, nil, nil, nil)
  if HAS_PRINT2 then
    check("p1, p0 carries 2: team_util skip", log_has("why=team_util team_util=2 target=2") ~= nil,
          LOG[#LOG])
  end
  reset_allies()
  for k in pairs(LOG) do LOG[k] = nil end
  st = { tick = NOW }
  PL.prep(st, W, info_at(143, 127, 1, 1), 143, 127, 6, nil, nil, nil)
  check("no ally claim: no team_util skip", log_has("why=team_util") == nil, LOG[#LOG])
end

-- ── 6. targets_label ─────────────────────────────────────────────────────
print("6. targets_label")
do
  PP.set_targets(0.20, 0.50, 0.30, 0, "default")
  check("per_n 8, total 12: u=2", PP.targets_label(12) == "tgt 20/50/30/u=2 (default)", PP.targets_label(12))
  check("per_n 8, no total: u=n/8", PP.targets_label() == "tgt 20/50/30/u=n/8 (default)", PP.targets_label())
  C.PP_UTIL_PER_PILLS = 0
  check("knob off: the share", PP.targets_label(12) == "tgt 20/50/30/0 (default)", PP.targets_label(12))
  C.PP_UTIL_PER_PILLS = 8
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
