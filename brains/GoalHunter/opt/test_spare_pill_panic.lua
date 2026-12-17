-- =========================================================================
-- test_spare_pill_panic.lua -- standalone unit tests (2026-12-05) for
-- C.PANIC_BUILD_SPARE_PILL in builder.spare_pill_panic / builder.set_mode:
-- a carried pill with no job (utility target 0, the attack_pill take will
-- not drop it as a pillbox blocker) goes out on the in-combat guard drop
-- while the tank keeps its take.
-- Recorded case 20261204_233909_2_helm_vs_mast_bcb bot0 t=26919-27244:
-- blitz soldier (C1, pill #4 at (144,119)) in blitz_wait at its setup point
-- (139,127), 1 pill aboard, HELM portfolio 20/50/30/0.
--   1. knob: on by default, off in KEEL and MAST.
--   2. blitz soldier, util 0: panic build (place_pill), tank goal kept.
--   3. knob off: nothing changes (suppressed, no log).
--   4. util target > 0 (15% share): hold the pill, no log.
--   5. shielded take that still needs the blocker (build_walls, and a
--      commander's approach): no panic build.
--   6. blitz_wait (commander, shield up) and a solo charge: panic build.
--   7. spike reservations: reserve, plan tile, pair second pill -> hold.
--   8. builder out, too few trees -> hold.
--   9. blitz window open: the net's "blitz_active" does not block the drop
--      (it still blocks an ordinary new pill).
--  10. the log is edge-triggered.
-- No engine: road everywhere, walk sim stubbed.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_spare_pill_panic.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end },
  { __call = function(_, s) LOG[#LOG + 1] = s end })
_G.print2 = function(s) LOG[#LOG + 1] = s end

local C   = require("constants")
C.PP_UTIL_PER_PILLS = 0   -- 2026-12-10: this file needs no utility reserve (ceil(total / 8): test_pp_util_per_pills.lua)
local U   = require("util")
local PF  = require("pathfinder")
local SQ  = require("squad")
local PP  = require("pill_portfolio")
local B   = require("builder")

U.ttype      = function() return 4 end       -- road everywhere (placeable)
U.ttype_peek = function() return 4 end
PF.wall_hp_between = function() return 0 end
_G.cpf_lgm_travel_ticks_map = function() return 10 end
_G.cpf_estimate_tank_travel_ticks = _G.cpf_estimate_tank_travel_ticks or function() return 10 end

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

local DEFAULT_ON = C.PANIC_BUILD_SPARE_PILL
-- HELM shares (20/50/30/0), whatever the defaults are today.
PP.set_targets(0.20, 0.50, 0.30, 0, "default")

local ME = 0
local function world()
  return { pills = {
    [4]  = { mx = 144, my = 119, health = 15, owner = "hostile" },
    [9]  = { mx = 130, my = 130, health = 15, owner = "friendly" },
    [11] = { in_tank = true, owner = "friendly", carrier = ME },
  }, bases = {}, pill_at = {}, base_at = {} }
end
local function info(o)
  o = o or {}
  return { player_number = ME, tankx = (o.tmx or 139) * 256 + 128, tanky = 127 * 256 + 128,
           carried_pills = o.carry or 1, man_status = o.man or C.LGM_INTANK,
           inboat = false, trees = o.trees or 11, armour = 40, shells = 20 }
end
local function soldier_goal()
  return { kind = "attack_pill", mx = 144, my = 119, target_id = 4,
           substate = "blitz_wait", _blitz = true, _blitz_committed = true }
end
local function run(goal, o)
  o = o or {}
  LOG = {}
  local st = o.state or { tick = 26919, squad_role = "s", squad_cmdr = 1 }
  st.builder = st.builder or {}
  st.perc = st.perc or { enemy_tanks = {} }
  local w = o.world or world()
  local ok, err = pcall(B.set_mode, st, w, info(o), goal)
  if not ok then print("    set_mode error: " .. tostring(err)) end
  return st.builder, st, ok
end
local function logged(pat)
  for _, s in ipairs(LOG) do if s:find(pat) then return s end end
  return nil
end

-- ── 1. knobs ─────────────────────────────────────────────────────────────
print("1. knobs")
-- Andrew, 2026-12-07: default off; the rest of this file tests the knob on.
check("PANIC_BUILD_SPARE_PILL default false", DEFAULT_ON == false, DEFAULT_ON)
C.PANIC_BUILD_SPARE_PILL = true

-- ── 2. recorded: blitz soldier, util 0 ───────────────────────────────────
print("2. recorded bot0: blitz soldier in blitz_wait, 1 pill, util 0")
local NB = C.BLITZ_NO_BUILD_ACTIVE
C.BLITZ_NO_BUILD_ACTIVE = false   -- window cases are in section 9
do
  local g = soldier_goal()
  local b, st, ok = run(g)
  check("set_mode runs", ok)
  check("builder mode place_pill", b.mode == "place_pill", b.mode)
  check("  spare_panic flag set", b.spare_panic == true, b.spare_panic)
  check("  target is a guard spot near the tank",
        b.pill_target and U.cdist(139, 127, b.pill_target.mx, b.pill_target.my) <= C.DEFENSIVE_BUILD_MAX_DIST,
        b.pill_target and (b.pill_target.mx .. "," .. b.pill_target.my))
  check("  tank goal kept (blitz_wait)", g.substate == "blitz_wait" and g.kind == "attack_pill", g.substate)
  local s = logged("^SPARE_PILL_PANIC")
  if HAS_PRINT2 then
    check("  log line", s == "SPARE_PILL_PANIC t=26919 carry=1 util_target=0 why=blitz_soldier -> panic build", s)
  end
  -- A soldier still on the approach is a soldier too.
  g = soldier_goal(); g.substate = "approach"
  b = run(g)
  check("soldier on the approach: panic build", b.mode == "place_pill", b.mode)
end

-- ── 3. knob off ──────────────────────────────────────────────────────────
print("3. knob off")
do
  C.PANIC_BUILD_SPARE_PILL = false
  local b = run(soldier_goal())
  check("knob off: mode suppressed (old)", b.mode == "suppressed", b.mode)
  check("knob off: no spare flag", b.spare_panic == nil, b.spare_panic)
  check("knob off: no log", logged("SPARE_PILL_PANIC") == nil, logged("SPARE_PILL_PANIC"))
  C.PANIC_BUILD_SPARE_PILL = true
end

-- ── 4. util target > 0 ───────────────────────────────────────────────────
print("4. utility target > 0")
do
  PP.set_targets(0.20, 0.45, 0.20, 0.15, "default")
  local b = run(soldier_goal())
  check("util 15%: pill held (suppressed)", b.mode == "suppressed", b.mode)
  check("util 15%: no log", logged("SPARE_PILL_PANIC") == nil)
  PP.set_targets(0.20, 0.50, 0.30, 0, "default")
  b = run(soldier_goal())
  check("util back to 0: panic build", b.mode == "place_pill", b.mode)
end

-- ── 5. take still needs the blocker ──────────────────────────────────────
print("5. shielded take that still needs the blocker")
do
  local g = { kind = "attack_pill", mx = 144, my = 119, target_id = 4,
              substate = "build_walls", wall_shield = true, wall_mx = 141, wall_my = 124 }
  local b = run(g, { state = { tick = 500 } })
  check("build_walls: mode wall_shield (pill for the blocker)", b.mode == "wall_shield", b.mode)
  check("build_walls: no spare flag", b.spare_panic == nil)
  check("build_walls: no log", logged("SPARE_PILL_PANIC") == nil)
  g = { kind = "attack_pill", mx = 144, my = 119, target_id = 4, substate = "approach",
        _blitz = true, _blitz_cmdr = true }
  b = run(g, { state = { tick = 501, squad_role = "c" } })
  check("commander approach (shield ahead): suppressed", b.mode == "suppressed", b.mode)
  g = { kind = "attack_pill", mx = 144, my = 119, target_id = 4, substate = "plan_position" }
  b = run(g, { state = { tick = 502 } })
  check("solo plan_position: suppressed", b.mode == "suppressed", b.mode)
  b = run({ kind = "attack_base", mx = 137, my = 121 }, { state = { tick = 503 } })
  check("not a pill take: no spare panic", b.spare_panic == nil and b.mode ~= "place_pill", b.mode)
end

-- ── 6. blitz_wait (commander) and charge ─────────────────────────────────
print("6. commander blitz_wait and solo charge")
do
  local g = { kind = "attack_pill", mx = 144, my = 119, target_id = 4, substate = "blitz_wait",
              _blitz = true, _blitz_cmdr = true }
  local b = run(g, { state = { tick = 600, squad_role = "c" } })
  check("commander blitz_wait: panic build", b.mode == "place_pill", b.mode)
  if HAS_PRINT2 then
    check("  why=blitz_wait", logged("why=blitz_wait") ~= nil, LOG[1])
  end
  g = { kind = "attack_pill", mx = 144, my = 119, target_id = 4, substate = "charge" }
  b = run(g, { state = { tick = 601 } })
  check("solo charge: panic build", b.mode == "place_pill", b.mode)
  if HAS_PRINT2 then
    check("  why=charge", logged("why=charge") ~= nil, LOG[1])
  end
end

-- ── 7. spike reservations ────────────────────────────────────────────────
print("7. spike reservations")
do
  local saved = { C.FOCUS_SPIKE_RULE, C.FOCUS_SPIKE_ADAPTIVE_SPOT, C.FOCUS_SPIKE_ALL_AGGRO, C.FOCUS_SPIKE_PAIR }
  -- all-aggro reserve
  C.FOCUS_SPIKE_RULE, C.FOCUS_SPIKE_ADAPTIVE_SPOT, C.FOCUS_SPIKE_ALL_AGGRO = "cluster", true, true
  local st = { tick = 700, squad_role = "s", _fs = { active = { id = 1, adaptive = true, tiles = {} } } }
  local b = run(soldier_goal(), { state = st })
  check("spike reserve: held", b.mode == "suppressed", b.mode)
  if HAS_PRINT2 then
    check("  hold (spike_reserve) logged", logged("hold %(spike_reserve%)") ~= nil, LOG[1])
  end
  C.FOCUS_SPIKE_ALL_AGGRO = false
  -- our tile of a passed plan
  C.FOCUS_SPIKE_RULE = "deny"
  st = { tick = 701, squad_role = "s",
         _fs = { active = { id = 2, tiles = { { mx = 150, my = 150, pn = ME } } } } }
  b = run(soldier_goal(), { state = st })
  check("spike plan tile: held", b.mode == "suppressed", b.mode)
  if HAS_PRINT2 then
    check("  hold (spike_plan) logged", logged("hold %(spike_plan%)") ~= nil, LOG[1])
  end
  -- pair second pill due
  C.FOCUS_SPIKE_RULE, C.FOCUS_SPIKE_PAIR = "count", "solo"
  st = { tick = 702, squad_role = "s", _spike = { pair = { phase = "second_wait", mx = 150, my = 150 } } }
  b = run(soldier_goal(), { state = st })
  check("spike pair second pill: held", b.mode == "suppressed", b.mode)
  if HAS_PRINT2 then
    check("  hold (spike_pair) logged", logged("hold %(spike_pair%)") ~= nil, LOG[1])
  end
  C.FOCUS_SPIKE_RULE, C.FOCUS_SPIKE_ADAPTIVE_SPOT, C.FOCUS_SPIKE_ALL_AGGRO, C.FOCUS_SPIKE_PAIR =
    saved[1], saved[2], saved[3], saved[4]
  b = run(soldier_goal(), { state = { tick = 703, squad_role = "s" } })
  check("no reservation: panic build", b.mode == "place_pill", b.mode)
end

-- ── 8. builder out / trees ───────────────────────────────────────────────
print("8. builder out, too few trees")
do
  local b = run(soldier_goal(), { man = C.LGM_MOVING })
  check("builder out: no place_pill", b.mode ~= "place_pill", b.mode)
  if HAS_PRINT2 then
    check("  hold (builder_out)", logged("hold %(builder_out%)") ~= nil, LOG[1])
  end
  b = run(soldier_goal(), { trees = 2 })
  check("2 trees: held", b.mode == "suppressed", b.mode)
  if HAS_PRINT2 then
    check("  hold (trees 2<4)", logged("hold %(trees 2<4%)") ~= nil, LOG[1])
  end
  b = run(soldier_goal(), { carry = 0 })
  check("nothing carried: nothing", b.mode == "suppressed" and logged("SPARE_PILL_PANIC") == nil, b.mode)
end

-- ── 9. blitz window open ─────────────────────────────────────────────────
print("9. blitz window open (BLITZ_NO_BUILD_ACTIVE)")
do
  C.BLITZ_NO_BUILD_ACTIVE = true
  local real = SQ.blitz_window
  SQ.blitz_window = function() return { pill = 4, cmdr = 1, live = true } end
  local b = run(soldier_goal())
  check("window open: spare drop still goes (place_pill)", b.mode == "place_pill", b.mode)
  check("  no PLACE_BLOCKED", logged("PLACE_BLOCKED") == nil, logged("PLACE_BLOCKED"))
  local st = { tick = 26919 }
  -- C.STRATEGIC_PLACE_DURING_ATTACK_PILL off: refused at any range (2.2.1).
  local sdap = C.STRATEGIC_PLACE_DURING_ATTACK_PILL
  C.STRATEGIC_PLACE_DURING_ATTACK_PILL = false
  check("window open: an ordinary new pill is still blitz_active",
        B.place_tile_check(st, world(), info(), 140, 126, 26919) == "blitz_active")
  -- Knob on (2026-12-05): refused only while the tank is in the pill's fire
  -- range. (139,127) is 9.4 tiles from #4 (144,119); (144,127) is 8.0.
  C.STRATEGIC_PLACE_DURING_ATTACK_PILL = true
  check("window open, knob on, tank 9.4 tiles out: no refusal",
        B.place_tile_check(st, world(), info(), 140, 126, 26919) == nil)
  check("window open, knob on, tank 8.0 tiles out: blitz_active",
        B.place_tile_check(st, world(), info({ tmx = 144 }), 140, 126, 26919) == "blitz_active")
  C.STRATEGIC_PLACE_DURING_ATTACK_PILL = sdap
  -- Knob off in a window: the old path (no drop, suppressed).
  C.PANIC_BUILD_SPARE_PILL = false
  b = run(soldier_goal())
  check("window open, knob off: suppressed (old)", b.mode == "suppressed", b.mode)
  C.PANIC_BUILD_SPARE_PILL = true
  SQ.blitz_window = real
end
C.BLITZ_NO_BUILD_ACTIVE = NB

-- ── 10. edge-triggered log ───────────────────────────────────────────────
print("10. edge-triggered log")
do
  local st = { tick = 1000, squad_role = "s" }
  run(soldier_goal(), { state = st })
  local n1 = #LOG
  st.tick = 1001
  run(soldier_goal(), { state = st })
  local again = logged("SPARE_PILL_PANIC")
  if HAS_PRINT2 then
    check("first tick logs", n1 >= 1, n1)
  end
  check("second tick, same verdict: no new line", again == nil, again)
  st.tick = 1002
  run(soldier_goal(), { state = st, man = C.LGM_MOVING })
  if HAS_PRINT2 then
    check("verdict change logs again", logged("hold %(builder_out%)") ~= nil, LOG[1])
  end
end

-- ── 11. LGM_TRIP_REAL_START spot cache ───────────────────────────────────
-- Peer re-review N3 (2026-12-05): with the knob on, each unreachable guard
-- spot candidate costs two walk sims, and the check runs every tick while it
-- holds. The verdict is reused for LGM_TRIP_REAL_START_SPOT_CACHE_TICKS.
print("11. LGM_TRIP_REAL_START spot cache")
do
  check("SPOT_CACHE_TICKS 25", C.LGM_TRIP_REAL_START_SPOT_CACHE_TICKS == 25,
        C.LGM_TRIP_REAL_START_SPOT_CACHE_TICKS)
  local real_map, real_tt = _G.cpf_lgm_travel_ticks_map, _G.cpf_lgm_travel_ticks
  local K = C.LGM_TRIP_REAL_START
  local sims = 0
  _G.cpf_lgm_travel_ticks_map = function() sims = sims + 1; return -1 end
  _G.cpf_lgm_travel_ticks     = function() sims = sims + 1; return -1 end
  local function tick(st, t, o, g)
    st.tick = t
    local n = sims
    local ro = { state = st }
    for k, v in pairs(o or {}) do ro[k] = v end
    local b = run(g or soldier_goal(), ro)
    return sims - n, b
  end
  C.LGM_TRIP_REAL_START = true
  local st = { tick = 2000, squad_role = "s" }
  local n, b = tick(st, 2000)
  if HAS_PRINT2 then
    check("knob on, all unreachable: hold no_spot", logged("hold %(no_spot%)") ~= nil and b.mode == "suppressed", b.mode)
  end
  check("  first call walks (centre + real start)", n > 0, n)
  local first = n
  n = tick(st, 2001)
  check("  +1 tick: no walk sim (cached)", n == 0, n)
  n = tick(st, 2024)
  check("  +24 ticks: no walk sim (cached)", n == 0, n)
  n = tick(st, 2025)
  check("  +25 ticks: searched again", n == first, n)
  n = tick(st, 2026, { tmx = 140 })
  check("  tank square change: searched again", n > 0, n)
  n = tick(st, 2027, { tmx = 140, carry = 2 })
  check("  carry change: searched again", n > 0, n)
  local g = soldier_goal(); g.mx, g.my = 145, 119
  n = tick(st, 2028, { tmx = 140, carry = 2 }, g)
  check("  take pill change: searched again", n > 0, n)
  n = tick(st, 2029, { tmx = 140, carry = 2 }, g)
  check("  same again: cached", n == 0, n)
  st.perc = { enemy_tanks = { { mx = 150, my = 127, dist = 11 } } }
  n = tick(st, 2030, { tmx = 140, carry = 2 }, g)
  check("  threat square change (enemy tank seen): searched again", n > 0, n)
  st.perc = { enemy_tanks = {} }
  -- Knob off: no cache, the old every-call search.
  C.LGM_TRIP_REAL_START = false
  st = { tick = 3000, squad_role = "s" }
  n = tick(st, 3000)
  local n2 = tick(st, 3001)
  check("knob off: searches every call", n > 0 and n2 == n, n2)
  check("knob off: no cache record", st.builder._spare_spot == nil, st.builder._spare_spot)
  C.LGM_TRIP_REAL_START = K
  _G.cpf_lgm_travel_ticks_map, _G.cpf_lgm_travel_ticks = real_map, real_tt
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
