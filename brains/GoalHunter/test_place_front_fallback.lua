-- =========================================================================
-- test_place_front_fallback.lua -- standalone unit tests (2026-12-05) for
-- C.PLACE_FRONT_FALLBACK (place_fallback.lua + the eval_place_pill_strategic
-- hook in goals.lua):
--   * knob off: same rows as before, the module is never loaded
--   * the normal place goal running: no fallback
--   * 10 s of no usable spot: step 1, band 2; band 2/4/6/8 every 5 s
--   * the pick: closest to the front, the 5-tile enemy rule, pill range rule
--   * a placement resets the clock
--   * step 2: band 8 with no tile, and armour <= 15 with 2 pills for 30 s
--   * the focused spike reserve holds
--   * the pick = the old full sort pick; the pick cache and its resets
--   * C.PLACE_FALLBACK_SPACING: friendly pill spacing in the step 1 pick;
--     panic steps unchanged
-- No engine: influence is a stub (x < 150 enemy -30, x >= 150 ours +20), so
-- the front line is the x = 149 / 150 columns.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_place_front_fallback.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
local function cap(s) LOG[#LOG + 1] = tostring(s) end
package.loaded["print2"] = cap
_G.print2 = cap

local C       = require("constants")
local FREE_CLOCK_DEFAULT = C.PLACE_FALLBACK_FREE_CLOCK
C.PLACE_FALLBACK_FREE_CLOCK = false   -- the sections above "free clock" test the plain clock
local U       = require("util")
local cpf     = require("cpathfinder")
local threat  = require("threat")
local PP      = require("pill_portfolio")
local danger  = require("danger")
local squad   = require("squad")
local builder = require("builder")
local G       = require("goals")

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
cpf.influence_at   = function(x, y) return (x < 150) and -30 or 20 end
cpf.smart_cost_dij_only = function() return 10 end
local PLACEABLE = function() return true end
U.is_placeable     = function(x, y, w) return PLACEABLE(x, y) end
U.los_coverage     = function() return 0 end
U.ttype            = function() return 4 end
U.ttype_peek       = function() return 4 end   -- PLACE_SUPPORT_TERMS reads terrain (all road)
threat.at          = function() return 0 end
threat.coverage_at = function() return 0 end
threat.pill_at     = function() return 0 end
danger.should_panic_build = function() return false, 0, "test" end
squad.blitz_shot_lines = function() return nil end
builder.place_tile_valid = function() return true end
local GUARD = { 160, 131 }
builder.guard_build_spot = function() return GUARD[1], GUARD[2], 1 end
_G.cpf_dijkstra_lookup_by_kind = function() return 20 end
_G.cpf_estimate_tank_travel_ticks = function() return 50 end
_G.cpf_lgm_travel_ticks_map = function() return 10 end
_G.KIND_NORMAL = 0

C.BLITZ_NO_BUILD_ACTIVE    = false
C.PLACE_PILL_MAN_PATH_SAFE = false
C.PLACE_PILL_BEHIND_ONLY   = false
C.FOCUS_SPIKE_BASE_RULE = false
C.FOCUS_SPIKE_PILL_RULE = false
C.FOCUS_SPIKE_PAIR      = "off"
C.FOCUS_SPIKE_ENABLED   = false
C.PILL_PLACE_TURTLE     = false
PP.set_targets(0, 0, 1, 0, "test")         -- every pill is wanted as aggro

local LOW_FLOOR, HIGH_FLOOR = -1e9, 1e9
local function floor(v)
  C.STRATEGIC_PLACE_MIN_SCORE       = v
  C.STRATEGIC_PLACE_MIN_SCORE_FLOOR = v
end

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

local TMX, TMY = 156, 128
local function info(o)
  o = o or {}
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128,
           carried_pills = o.carry or 3, man_status = o.man or C.LGM_INTANK, inboat = false,
           armour = o.armour or 40, shells = 40, trees = 40, mines = 0, player_number = 0 }
end
local function new_state(t)
  return { tick = t or 30000, perc = { enemy_tanks = {} } }
end
local function world(pills) return { pills = pills or {}, bases = {}, pill_at = {}, base_at = {} } end
local function ev(st, w, o)
  local ok, r = pcall(eval_pps, st, w or world(), info(o), TMX, TMY, false, 40, nil)
  if not ok then print("    eval error: " .. tostring(r)); return nil end
  return r
end
local function logged(pat)
  for _, s in ipairs(LOG) do if s:find(pat) then return s end end
  return nil
end
local function count(pat)
  local n = 0
  for _, s in ipairs(LOG) do if s:find(pat) then n = n + 1 end end
  return n
end
-- Run a "no usable spot" sequence: one eval every 50 brain ticks.
local function run_to(st, w, t_end, o)
  local r
  while st.tick < t_end do
    st.tick = st.tick + 50
    r = ev(st, w, o)
  end
  return r
end

-- ── 0. knobs ─────────────────────────────────────────────────────────────
print("0. knobs")
check("default PLACE_FRONT_FALLBACK = true", C.PLACE_FRONT_FALLBACK == true)
check("TRY 500 / STEP 2 tiles / STEP 250 / MAX 8 / ENEMY 5",
      C.PLACE_FRONT_FALLBACK_TRY_TICKS == 500 and C.PLACE_FRONT_FALLBACK_STEP_TILES == 2
      and C.PLACE_FRONT_FALLBACK_STEP_TICKS == 250 and C.PLACE_FRONT_FALLBACK_MAX_TILES == 8
      and C.PLACE_FRONT_FALLBACK_ENEMY_TILES == 5)
check("PRESETS.keel PLACE_FRONT_FALLBACK = false", C.PRESETS.keel.PLACE_FRONT_FALLBACK == false)
check("PRESETS.mast PLACE_FRONT_FALLBACK = false", C.PRESETS.mast.PLACE_FRONT_FALLBACK == false)

-- ── 1. knob off: byte-identical ──────────────────────────────────────────
print("1. knob off")
local off_rows = {}
do
  C.PLACE_FRONT_FALLBACK = false
  LOG = {}
  floor(LOW_FLOOR)
  local st = new_state()
  local r = ev(st)
  off_rows.normal = r
  check("knob off: normal row", r ~= nil and r.goal.kind == "place_pill_strategic", r)
  floor(HIGH_FLOOR)
  st = new_state()
  local any = false
  while st.tick < 32000 do
    st.tick = st.tick + 50
    if ev(st) then any = true end
  end
  check("knob off: no row for 2,000 ticks of LOWSCORE (old: keep carrying)", not any)
  check("knob off: no clock state", st._pff == nil, st._pff)
  check("knob off: no PLACE_FALLBACK log", logged("PLACE_FALLBACK") == nil, logged("PLACE_FALLBACK"))
  check("knob off: place_fallback.lua never loaded", package.loaded["place_fallback"] == nil)
  C.PLACE_FRONT_FALLBACK = true
  floor(LOW_FLOOR)
  local on = ev(new_state())
  check("knob on, step 0: same tile as knob off",
        on and r == nil and true or (on and off_rows.normal and on.goal.mx == off_rows.normal.goal.mx
          and on.goal.my == off_rows.normal.goal.my), on and (on.goal.mx .. "," .. on.goal.my))
  check("knob on, step 0: same cost", on and off_rows.normal and on.cost == off_rows.normal.cost,
        on and on.cost)
  check("knob on, step 0: same desc", on and off_rows.normal and on.desc == off_rows.normal.desc)
  check("knob on, step 0: no fallback field", on and on.goal._place_fallback == nil)
end

-- ── 2. front ok: the normal place goal running gives no fallback ─────────
print("2. front ok")
do
  LOG = {}
  floor(LOW_FLOOR)
  local st = new_state()
  local r = ev(st)
  st.goal = r and r.goal
  check("normal row offered", r ~= nil and r.goal._place_fallback == nil)
  local last = run_to(st, world(), 31000)
  check("normal goal running 1,000 ticks: still the normal row",
        last ~= nil and last.goal._place_fallback == nil, last and last.goal._place_fallback)
  check("  clock not running", st._pff and st._pff.since == nil, st._pff and st._pff.since)
  check("  no PLACE_FALLBACK log", logged("PLACE_FALLBACK") == nil)
end

-- ── 3. 10 s of no spot: step 1, band 2; band grows every 5 s ─────────────
print("3. step 1 and the band")
local PF = require("place_fallback")
do
  LOG = {}
  floor(HIGH_FLOOR)
  local st = new_state(30000)
  local r = ev(st)
  check("t=0: LOWSCORE, no row", r == nil, r)
  check("t=0: clock started", st._pff and st._pff.since == 30000, st._pff and st._pff.since)
  r = run_to(st, world(), 30450)
  check("t=450 (9 s): still step 0, no row", r == nil, r)
  r = run_to(st, world(), 30500)
  check("t=500 (10 s): fallback row", r ~= nil and r.goal._place_fallback ~= nil, r)
  check("  band 2", r and r.goal._place_fallback == 2, r and r.goal._place_fallback)
  check("  pick on the front line, closest to our tank (150,128)",
        r and r.goal.mx == 150 and r.goal.my == 128, r and (r.goal.mx .. "," .. r.goal.my))
  check("  no scan score on the goal", r and r.goal._spot_score == nil)
  check("  not forced (normal cost chain)", r and not r.goal._place_forced and r.cost > 1, r and r.cost)
  local s = logged("^PLACE_FALLBACK t=30500 step=1 band=2 carry=3 front_fail_ticks=500 pick=%(150,128%)")
  if HAS_PRINT2 then
    check("  log line", s ~= nil, LOG[#LOG])
  end
  local bands = {}
  for _, t in ipairs({ 30750, 31000, 31250, 31500 }) do
    r = run_to(st, world(), t)
    bands[#bands + 1] = r and r.goal._place_fallback or -1
  end
  check("band 4 / 6 / 8 / 8 at 15 / 20 / 25 / 30 s",
        bands[1] == 4 and bands[2] == 6 and bands[3] == 8 and bands[4] == 8, table.concat(bands, "/"))
  if HAS_PRINT2 then
    check("edge-triggered: one log per band change (2, 4, 6, 8 = 4)",
          count("^PLACE_FALLBACK t=") == 4, count("^PLACE_FALLBACK t="))
  end
  -- step_of on its own
  st._pff.since = 1000
  local function band_at(t) st.tick = t; local _, b = PF.step_of(st); return b end
  check("step_of: 499 step 0, 500 band 2, 749 band 2, 750 band 4, 1250 band 8, 5000 band 8",
        select(1, (function() st.tick = 1499; return PF.step_of(st) end)()) == 0
        and band_at(1500) == 2 and band_at(1749) == 2 and band_at(1750) == 4
        and band_at(2250) == 8 and band_at(6000) == 8)
end

-- ── 4. the pick ──────────────────────────────────────────────────────────
print("4. pick: enemy tank and pill range rules")
local function fallback_at(w, ets)
  floor(HIGH_FLOOR)
  local st = new_state(30000)
  st.perc.enemy_tanks = ets or {}
  ev(st, w)
  return run_to(st, w, 30500), st
end
do
  LOG = {}
  -- Enemy tank at (148,128): tiles closer than 5 are out. x=150 |dy|<=4 and
  -- x=149 |dy|<=4 fail; (150,123) and (150,133) tie on tank distance, the
  -- lower row wins.
  -- (Called on PF.pick: in a full eval a visible enemy tank 8 tiles away
  -- can fire the existing offensive build first.)
  local st = new_state(30500)
  st.perc.enemy_tanks = { { mx = 148, my = 128, dist = 8 } }
  local px, py, pd, ptd, nb, nu = PF.pick(st, world(), info(), TMX, TMY, TMX, TMY, 12, 2,
                                          function() return false end, nil, false)
  check("enemy tank 5-tile rule: pick (150,123)", px == 150 and py == 123,
        tostring(px) .. "," .. tostring(py))
  check("  the pick is >= 5 tiles from the enemy tank, depth 0",
        px and U.edist(px, py, 148, 128) >= 5 and pd == 0)
  check("  unsafe tiles counted", nu and nu > 0, nu)
  -- Hostile pill at (142,128), range 8: (150,128) is at 8.0 (in range),
  -- (150,127) at 8.06 is out of range.
  local w = world({ [1] = { mx = 142, my = 128, owner = "hostile", health = 15 } })
  r = fallback_at(w)
  check("hostile pill range rule: pick (150,127)", r and r.goal.mx == 150 and r.goal.my == 127,
        r and (r.goal.mx .. "," .. r.goal.my))
  -- A dead or carried pill does not count.
  w = world({ [1] = { mx = 142, my = 128, owner = "hostile", health = 0 } })
  r = fallback_at(w)
  check("dead hostile pill: pick (150,128)", r and r.goal.mx == 150 and r.goal.my == 128,
        r and (r.goal.mx .. "," .. r.goal.my))
  -- A friendly pill does not count.
  w = world({ [1] = { mx = 142, my = 128, owner = "friendly", health = 15 } })
  r = fallback_at(w)
  check("friendly pill: pick (150,128)", r and r.goal.mx == 150 and r.goal.my == 128)
  -- Front tiles not placeable: the pick goes back to depth 2 (x = 152),
  -- inside band 2.
  PLACEABLE = function(x) return x >= 152 end
  r = fallback_at(world())
  check("front line full: pick depth 2 (152,128)", r and r.goal.mx == 152 and r.goal.my == 128,
        r and (r.goal.mx .. "," .. r.goal.my))
  PLACEABLE = function() return true end
  -- Unit helpers.
  check("depth(150) = 0, (151) = 1, (149) = 0, (148) nil, (153) band 2 nil",
        PF.depth(150, 128, 2) == 0 and PF.depth(151, 128, 2) == 1 and PF.depth(149, 128, 2) == 0
        and PF.depth(148, 128, 2) == nil and PF.depth(153, 128, 2) == nil)
  check("unsafe: tank at 4.9 tiles yes, at 5 no",
        PF.unsafe(150, 128, { { mx = 150, my = 132 } }, {}) == "enemy_tank"
        and PF.unsafe(150, 128, { { mx = 150, my = 133 } }, {}) == nil)
end

-- ── 5. a placement resets the clock ──────────────────────────────────────
print("5. placement resets the clock")
do
  LOG = {}
  floor(HIGH_FLOOR)
  local st = new_state(30000)
  ev(st)
  local r = run_to(st, world(), 30600)
  check("t=600: fallback with 3 pills", r and r.goal._place_fallback == 2, r and r.goal._place_fallback)
  st.tick = 30650
  r = ev(st, world(), { carry = 2 })
  check("carry 3 to 2: no fallback (clock restarted)", r == nil, r)
  check("  clock since = 30650", st._pff and st._pff.since == 30650, st._pff and st._pff.since)
  r = run_to(st, world(), 31100, { carry = 2 })
  check("450 ticks later: still step 0", r == nil, r)
  r = run_to(st, world(), 31150, { carry = 2 })
  check("500 ticks later: fallback band 2 again", r and r.goal._place_fallback == 2)
  st.tick = 31200
  ev(st, world(), { carry = 0 })
  check("carry 0: clock cleared", st._pff == nil)
end

-- ── 6. step 2: the panic build ───────────────────────────────────────────
print("6. step 2")
do
  LOG = {}
  floor(HIGH_FLOOR)
  -- Nothing placeable within 8 tiles of the front (x < 159).
  PLACEABLE = function(x) return x >= 159 end
  local st = new_state(30000)
  ev(st)
  local r = run_to(st, world(), 30500)
  check("band 2 with no tile: no row", r == nil, r)
  if HAS_PRINT2 then
    check("  HOLD log", logged("^PLACE_FALLBACK_HOLD t=30500 step=1 band=2 carry=3 front_fail_ticks=500 why=no safe tile") ~= nil,
          LOG[#LOG])
  end
  r = run_to(st, world(), 31200)
  check("band 6: still no row", r == nil, r)
  r = run_to(st, world(), 31250)
  check("band 8 (max) with no tile: panic row", r and r.goal._place_forced and r.goal._place_fallback_panic, r)
  check("  cost 1 at the guard spot (160,131)", r and r.cost == 1 and r.goal.mx == 160 and r.goal.my == 131)
  if HAS_PRINT2 then
    check("  log step=2 band=8", logged("^PLACE_FALLBACK t=31250 step=2 band=8 carry=3 .*pick=%(160,131%) why=band 8 max") ~= nil,
          LOG[#LOG])
  end
  PLACEABLE = function() return true end

  -- Armour 15 with 2 pills: panic only after 1,500 ticks (30 s) of it
  -- (Andrew 2026-12-05: give refuel a chance first). All placeable, so step
  -- 1 has a tile and the band-8 panic never fires: the only panic row here
  -- is the low-armour one.
  check("LOW_ARMOUR_TICKS 1500", C.PLACE_FRONT_FALLBACK_LOW_ARMOUR_TICKS == 1500,
        C.PLACE_FRONT_FALLBACK_LOW_ARMOUR_TICKS)
  local LA = { armour = 15, carry = 2 }
  -- Run evals every 50 ticks; return the first panic row and its tick.
  local function first_panic(st2, t_end, o)
    while st2.tick < t_end do
      st2.tick = st2.tick + 50
      local rr = ev(st2, world(), o)
      if rr and rr.goal._place_fallback_panic then return rr, st2.tick end
    end
    return nil
  end
  LOG = {}
  st = new_state(30000)
  r = ev(st, world(), LA)
  check("armour 15, carry 2: no panic at t=0", r == nil, r)
  check("  low clock started at 30000", st._pff and st._pff.low_since == 30000,
        st._pff and st._pff.low_since)
  if HAS_PRINT2 then
    check("  wait log once", count("^PLACE_FALLBACK_LOW_ARMOUR_WAIT t=30000 armour=15 carry=2 wait_ticks=1500 wait=first$") == 1,
          LOG[#LOG])
  end
  local pr, pt = first_panic(st, 31500, LA)
  check("  first panic at t=31500 (1,500 ticks)", pr and pt == 31500, pt)
  check("  panic row cost 1, forced", pr and pr.cost == 1 and pr.goal._place_forced, pr)
  if HAS_PRINT2 then
    check("  wait log still once", count("PLACE_FALLBACK_LOW_ARMOUR_WAIT") == 1, count("PLACE_FALLBACK_LOW_ARMOUR_WAIT"))
    check("  fire log", logged("^PLACE_FALLBACK t=31500 step=2 band=8 carry=2 front_fail_ticks=1500 pick=%(160,131%) why=armour 15<=15 carry 2>=2 low since t=30000 %(wait 1500t%)$") ~= nil,
          LOG[#LOG])
  end
  st.tick = st.tick + 50; ev(st, world(), LA)
  if HAS_PRINT2 then
    check("  fire log once (edge-triggered)", count("why=armour") == 1, count("why=armour"))
  end

  -- Armour back above 15 resets the clock.
  st = new_state(30000)
  ev(st, world(), LA)
  first_panic(st, 31000, LA)
  st.tick = 31050
  r = ev(st, world(), { armour = 16, carry = 2 })
  check("armour 16 at 1,050 ticks: low clock reset", st._pff.low_since == nil, st._pff.low_since)
  local _, pt2 = first_panic(st, 33000, LA)
  check("  armour 15 again at 31100: panic at 32600, not 31500", pt2 == 32600, pt2)

  -- Carry 1 resets the clock.
  st = new_state(30000)
  ev(st, world(), { armour = 15, carry = 3 })
  first_panic(st, 31000, { armour = 15, carry = 3 })
  st.tick = 31050
  ev(st, world(), { armour = 15, carry = 1 })
  check("carry 1 at 1,050 ticks: low clock reset", st._pff.low_since == nil, st._pff.low_since)
  local pr3 = first_panic(st, 32000, { armour = 15, carry = 1 })
  check("  carry 1 for 1,000 more ticks: no low-armour panic", pr3 == nil, pr3)

  -- Refuel in between: armour 15 -> refuel to 40 -> shot down to 12. The
  -- 30 s starts again from the new low.
  st = new_state(30000)
  ev(st, world(), LA)
  first_panic(st, 30800, LA)
  for _ = 1, 6 do st.tick = st.tick + 50; ev(st, world(), { armour = 40, carry = 2 }) end
  check("refuel (armour 40): no low clock", st._pff.low_since == nil, st._pff.low_since)
  st.tick = st.tick + 50
  local relow = st.tick
  ev(st, world(), { armour = 12, carry = 2 })
  check("  low again at " .. relow, st._pff.low_since == relow, st._pff.low_since)
  local _, pt4 = first_panic(st, relow + 2000, { armour = 12, carry = 2 })
  check("  panic 1,500 ticks after the new low", pt4 == relow + 1500, pt4)
  if HAS_PRINT2 then
    check("  two wait logs (one per low spell)", count("PLACE_FALLBACK_LOW_ARMOUR_WAIT") >= 2,
          count("PLACE_FALLBACK_LOW_ARMOUR_WAIT"))
  end

  -- Several pills at low armour (Andrew 2026-12-05): the first goes after
  -- 1,500 ticks (30 s), each further one 500 ticks (10 s) after the previous
  -- low-armour drop.
  check("LOW_ARMOUR_NEXT_TICKS 500", C.PLACE_FRONT_FALLBACK_LOW_ARMOUR_NEXT_TICKS == 500,
        C.PLACE_FRONT_FALLBACK_LOW_ARMOUR_NEXT_TICKS)
  LOG = {}
  local L3 = { armour = 15, carry = 3 }
  local L2 = { armour = 15, carry = 2 }
  st = new_state(30000)
  ev(st, world(), L3)
  local _, p1 = first_panic(st, 31600, L3)
  check("3 pills: 1st drop at 1,500 ticks (t=31500)", p1 == 31500, p1)
  st.tick = 31550
  ev(st, world(), L2)                       -- the 1st pill is placed
  check("  drop restarts the low clock at 31550", st._pff.low_since == 31550, st._pff.low_since)
  check("  next wait 500", st._pff.low_wait == 500, st._pff.low_wait)
  if HAS_PRINT2 then
    check("  wait log wait=next", count("^PLACE_FALLBACK_LOW_ARMOUR_WAIT t=31550 armour=15 carry=2 wait_ticks=500 wait=next$") == 1,
          LOG[#LOG])
  end
  local p2r = first_panic(st, 32000, L2)
  check("  2nd not before +500 (none to t=32000)", p2r == nil, p2r)
  st.tick = 32050
  p2r = ev(st, world(), L2)
  check("  2nd at +500 (t=32050)", p2r and p2r.goal._place_fallback_panic == true, p2r)
  if HAS_PRINT2 then
    check("  2nd fire log shows the 500 wait",
          logged("^PLACE_FALLBACK t=32050 step=2 .*low since t=31550 %(wait 500t%)$") ~= nil, LOG[#LOG])
  end
  -- Armour up resets: the next low spell waits the full 1,500 again.
  st.tick = 32100
  ev(st, world(), { armour = 16, carry = 2 })
  check("armour 16 after a low drop: reset", st._pff.low_since == nil and st._pff.low_wait == nil,
        st._pff.low_wait)
  st.tick = 32150
  ev(st, world(), L2)
  check("  low again: wait 1500 (first)", st._pff.low_since == 32150 and st._pff.low_wait == 1500,
        st._pff.low_wait)
  local _, p3 = first_panic(st, 34000, L2)
  check("  panic 1,500 ticks after the new low (t=33650)", p3 == 33650, p3)
  -- A drop during the 30 s wait (not a low-armour drop) does not restart it.
  st = new_state(30000)
  ev(st, world(), L3)
  st.tick = 30500
  ev(st, world(), L2)
  check("drop before the panic is due: clock kept (since 30000, wait 1500)",
        st._pff.low_since == 30000 and st._pff.low_wait == 1500, st._pff.low_since)

  st = new_state(30000)
  r = ev(st, world(), { armour = 15, carry = 1 })
  check("armour 15, carry 1: no panic", r == nil, r)
  st = new_state(30000)
  r = ev(st, world(), { armour = 16, carry = 2 })
  check("armour 16, carry 2: no panic", r == nil, r)
end

-- ── 7. the spike reserve holds ───────────────────────────────────────────
print("7. holds")
do
  LOG = {}
  floor(HIGH_FLOOR)
  local st = new_state(30000)
  st._fs = { active = { adaptive = true, tiles = {} } }
  local k1, k2, k3, k4 = C.FOCUS_SPIKE_ALL_AGGRO, C.FOCUS_SPIKE_ADAPTIVE_SPOT, C.FOCUS_SPIKE_RULE, C.FOCUS_SPIKE_ENABLED
  C.FOCUS_SPIKE_ALL_AGGRO, C.FOCUS_SPIKE_ADAPTIVE_SPOT, C.FOCUS_SPIKE_RULE = true, true, "cluster"
  check("  (reserved)", G.spike.vote.reserved(st) == true)
  local any = false
  ev(st)
  while st.tick < 32000 do
    st.tick = st.tick + 50
    if ev(st, world(), { armour = 10 }) then any = true end
  end
  check("spike reserve: no row for 2,000 ticks (even armour 10 past the 1,500 wait)", not any)
  check("  no PLACE_FALLBACK pick / hold log", logged("^PLACE_FALLBACK t=") == nil
        and logged("^PLACE_FALLBACK_HOLD") == nil, logged("PLACE_FALLBACK"))
  C.FOCUS_SPIKE_ALL_AGGRO, C.FOCUS_SPIKE_ADAPTIVE_SPOT, C.FOCUS_SPIKE_RULE, C.FOCUS_SPIKE_ENABLED = k1, k2, k3, k4
  -- An active attack_pill goal: the eval returns before the scan
  -- (C.STRATEGIC_PLACE_DURING_ATTACK_PILL off, the 2.2.1 rule).
  local sdap = C.STRATEGIC_PLACE_DURING_ATTACK_PILL
  C.STRATEGIC_PLACE_DURING_ATTACK_PILL = false
  st = new_state(30000)
  st.goal = { kind = "attack_pill", mx = 140, my = 128 }
  any = false
  while st.tick < 31000 do
    st.tick = st.tick + 50
    if ev(st) then any = true end
  end
  check("active attack_pill: no row (the scan never runs)", not any)
  -- Knob on (2026-12-05): with pills aboard the scan runs on attack_pill.
  C.STRATEGIC_PLACE_DURING_ATTACK_PILL = true
  floor(LOW_FLOOR)
  st = new_state(30000)
  st.goal = { kind = "attack_pill", mx = 140, my = 128 }
  local r = ev(st)
  check("STRATEGIC_PLACE_DURING_ATTACK_PILL on: attack_pill offers a row",
        r ~= nil and r.goal.kind == "place_pill_strategic", r)
  C.STRATEGIC_PLACE_DURING_ATTACK_PILL = sdap
end

-- ── 7b. held time does not count on the front fail clock ────────────────
-- Peer review 2026-12-05: the clock kept running while the scan returned
-- before decide() (here: an attack_pill take), so the next scan after a
-- 30 s take was already deep in step 1.
print("7b. held time pauses the clock")
do
  LOG = {}
  -- The hold below is the attack_pill early return (knob off).
  local sdap = C.STRATEGIC_PLACE_DURING_ATTACK_PILL
  C.STRATEGIC_PLACE_DURING_ATTACK_PILL = false
  floor(HIGH_FLOOR)
  check("gap constant 100", PF.GAP_TICKS == 100, PF.GAP_TICKS)
  local st = new_state(30000)
  local r = ev(st)
  check("t=0: scan fails, clock started", r == nil and st._pff and st._pff.since == 30000,
        st._pff and st._pff.since)
  st.goal = { kind = "attack_pill", mx = 140, my = 128 }
  while st.tick < 33000 do st.tick = st.tick + 50; ev(st) end
  st.goal = nil
  st.tick = 33050
  r = ev(st)
  check("after a 30 s take: step 0, no row", r == nil, r and r.goal._place_fallback)
  check("  since moved forward by the gap (30000 + 3050)", st._pff.since == 33050, st._pff.since)
  r = run_to(st, world(), 33500)
  check("  450 ticks after the take: still no row", r == nil, r)
  r = run_to(st, world(), 33550)
  check("  500 ticks after the take: band 2", r ~= nil and r.goal._place_fallback == 2,
        r and r.goal._place_fallback)
  -- A gap of exactly 100 is not a pause.
  st = new_state(40000)
  ev(st)
  st.tick = 40100; ev(st)
  check("gap 100: since unchanged", st._pff.since == 40000, st._pff.since)
  st.tick = 40201; ev(st)
  check("gap 101: since moved by 101", st._pff.since == 40101, st._pff.since)
  C.STRATEGIC_PLACE_DURING_ATTACK_PILL = sdap
end

-- ── 7d. an owed spike plan tile hold pauses the clock ───────────────────
-- Peer re-review N1 (2026-12-05): decide() returned for vote.my_tiles after
-- it had set s.last, so the clock ran through the whole plan hold and the
-- bot could jump to band 8 / panic when the plan ended.
print("7d. spike plan hold pauses the clock")
do
  LOG = {}
  floor(HIGH_FLOOR)
  local real = G.spike.vote.my_tiles
  local owe = false
  local owed_calls = 0
  G.spike.vote.my_tiles = function(...) if owe then owed_calls = owed_calls + 1; return true end return real(...) end
  local st = new_state(30000)
  ev(st)
  check("t=0: clock started", st._pff and st._pff.since == 30000, st._pff and st._pff.since)
  owe = true
  local any = false
  while st.tick < 33000 do st.tick = st.tick + 50; if ev(st) then any = true end end
  check("30 s plan hold: no row", not any)
  check("  the hold reached decide() (my_tiles asked every eval)", owed_calls >= 59, owed_calls)
  check("  s.last not moved during the hold", st._pff.last == 30000, st._pff.last)
  owe = false
  st.tick = 33050
  local r = ev(st)
  check("plan ends: step 0, no row", r == nil, r and r.goal._place_fallback)
  check("  since moved forward by the gap (33050)", st._pff.since == 33050, st._pff.since)
  local step, band = PF.step_of(st)
  check("  band not advanced (step 0)", step == 0 and band == 0, band)
  r = run_to(st, world(), 33550)
  check("  500 ticks after the hold: band 2, not 8", r and r.goal._place_fallback == 2,
        r and r.goal._place_fallback)
  G.spike.vote.my_tiles = real
end

-- ── 7c. harvest follow-through on a fallback tile keeps the clock ───────
-- Peer review 2026-12-05: the follow-through goal had no _place_fallback, so
-- clock() read it as the normal front try and cleared `since`; a failed
-- forest fallback tile then restarted the 500 ticks.
print("7c. follow-through keeps _place_fallback")
do
  LOG = {}
  floor(HIGH_FLOOR)
  local st = new_state(30000)
  ev(st)
  local r = run_to(st, world(), 30600)
  check("t=600: fallback row band 2", r and r.goal._place_fallback == 2, r and r.goal._place_fallback)
  st.goal = r.goal
  -- init.lua's dispatch record for a forest tile (harvest trip).
  st._place_trip = { mx = r.goal.mx, my = r.goal.my, tick = 30600, harvest = true,
                     origin = "strategic", left = false }
  st.tick = 30650
  local ft = ev(st, world(), { man = C.LGM_MOVING })
  check("trip stamped with the band", st._place_trip.place_fallback == 2, st._place_trip.place_fallback)
  check("follow-through row carries _place_fallback 2",
        ft and ft.goal.follow_through and ft.goal._place_fallback == 2, ft and ft.goal._place_fallback)
  check("  clock still running (since 30000)", st._pff.since == 30000, st._pff.since)
  st.goal = ft.goal
  for _ = 1, 4 do st.tick = st.tick + 50; ev(st, world(), { man = C.LGM_MOVING }) end
  check("follow-through goal running 200 ticks: since kept", st._pff.since == 30000, st._pff.since)
  check("  not front", st._pff.front == false, st._pff.front)
  -- The builder comes back with the tile failed: the next scan is past the
  -- try time, not a fresh 500 ticks.
  st._place_trip = nil
  st.goal = nil
  st.tick = st.tick + 50
  r = ev(st)
  check("failed fallback tile: next scan still step 1", r and r.goal._place_fallback ~= nil,
        r and r.goal._place_fallback)
  -- A trip for a normal (front) goal is not stamped.
  st = new_state(30000)
  floor(LOW_FLOOR)
  r = ev(st)
  st.goal = r.goal
  st._place_trip = { mx = r.goal.mx, my = r.goal.my, tick = 30000, harvest = true, origin = "strategic" }
  st.tick = 30050
  ft = ev(st, world(), { man = C.LGM_MOVING })
  check("front trip: not stamped, follow-through without _place_fallback",
        st._place_trip.place_fallback == nil and ft and ft.goal._place_fallback == nil)
  floor(HIGH_FLOOR)
end

-- ── 8. goal-selection wiring (source) ────────────────────────────────────
print("8. goal selection")
do
  local fh = io.open("goals.lua", "r")
  local src = fh:read("*a"); fh:close()
  check("hysteresis exemption has goal._place_fallback",
        src:find("c%.goal%._place_forced or c%.goal%._place_fallback") ~= nil)
  check("hysteresis exemption not widened to the follow-through hold",
        src:find("c%.goal%._place_fallback%s+and not c%.goal%.follow_through") ~= nil)
  check("persisted wsim kill not widened to the follow-through hold",
        src:find("%(not c%.goal%._place_fallback or c%.goal%.follow_through%)") ~= nil)
  check("wsim skips goal._place_fallback",
        src:find("not c%.goal%.follow_through%s+and not c%.goal%._place_fallback then") ~= nil)
end

-- ── 9. the pick: running best 8, and the pick cache ─────────────────────
-- Perf change 2026-12-05 (Andrew approved caching the pick): the pick keeps
-- a running best 8 (no full sort) and finds the exact depth only for safe
-- tiles; pick_cached reuses the result for PICK_CACHE_TICKS.
print("9. pick: same tile as the full sort; the pick cache")
do
  -- The pick before the change (full candidate list, full sort, first 8).
  local function ref_pick(state, world, info, tmx, tmy, sq_mx, sq_my, sq_r, band, excl)
    local pills = {}
    for _, p in pairs(world.pills or {}) do
      if (p.owner == "hostile" or p.owner == "neutral") and not p.in_tank
         and (p.health or 0) > 0 and p.mx then pills[#pills + 1] = p end
    end
    local ets = state.perc.enemy_tanks
    local cands, nb, nu = {}, 0, 0
    for dy = -sq_r, sq_r do
      for dx = -sq_r, sq_r do
        local cx, cy = U.mclamp(sq_mx + dx), U.mclamp(sq_my + dy)
        if U.is_placeable(cx, cy, world) and not excl(cx, cy) then
          local d = PF.depth(cx, cy, band)
          if d then
            nb = nb + 1
            if PF.unsafe(cx, cy, ets, pills) then nu = nu + 1
            else
              local ex, ey = cx - tmx, cy - tmy
              cands[#cands + 1] = { cx, cy, d, ex * ex + ey * ey }
            end
          end
        end
      end
    end
    table.sort(cands, function(a, b)
      if a[3] ~= b[3] then return a[3] < b[3] end
      if a[4] ~= b[4] then return a[4] < b[4] end
      if a[2] ~= b[2] then return a[2] < b[2] end
      return a[1] < b[1]
    end)
    for i = 1, math.min(#cands, 8) do
      local c = cands[i]
      if builder.place_tile_valid(info, world, c[1], c[2]) then
        return c[1], c[2], c[3], math.sqrt(c[4]), nb, nu
      end
    end
    return nil, nil, nil, nil, nb, nu
  end
  local NOEX = function() return false end
  -- A ragged front (x = 146..152 by row) and random holes, tanks, pills and
  -- invalid tiles: the pick must give the same answer as the full sort.
  local old_inf, old_valid = cpf.influence_at, builder.place_tile_valid
  math.randomseed(12345)
  local same, runs, picked = 0, 600, 0
  local first_diff
  for run = 1, runs do
    local fx = {}
    for y = 100, 160 do fx[y] = 146 + math.random(0, 6) end
    cpf.influence_at = function(x, y) return (x < (fx[y] or 150)) and -30 or 20 end
    local hole, bad = {}, {}
    for _ = 1, math.random(0, 120) do hole[math.random(138, 170) * 256 + math.random(110, 146)] = true end
    -- Invalid tiles (place_tile_valid false): up to 90 % of the tiles, so
    -- the valid pick often sits deep in, or past, the best 8.
    local pbad = math.random() * 0.9
    for x = 130, 175 do
      for y = 100, 160 do
        if math.random() < pbad then bad[x * 256 + y] = true end
      end
    end
    PLACEABLE = function(x, y) return not hole[x * 256 + y] end
    builder.place_tile_valid = function(_, _, x, y) return not bad[x * 256 + y] end
    local st = new_state(30000)
    for _ = 1, math.random(0, 3) do
      st.perc.enemy_tanks[#st.perc.enemy_tanks + 1] = { mx = math.random(140, 168), my = math.random(112, 144) }
    end
    local pl = {}
    for i = 1, math.random(0, 2) do
      pl[i] = { mx = math.random(132, 146), my = math.random(112, 144), owner = "hostile", health = 10 }
    end
    local w = world(pl)
    local band = 2 * math.random(1, 4)
    local tx, ty = math.random(150, 162), math.random(118, 138)
    local sr = math.random(12, 14)
    local a = { PF.pick(st, w, info(), tx, ty, tx, ty, sr, band, NOEX, nil, false) }
    local b = { ref_pick(st, w, info(), tx, ty, tx, ty, sr, band, NOEX) }
    local ok = true
    for i = 1, 6 do if a[i] ~= b[i] then ok = false end end
    if ok then same = same + 1 elseif not first_diff then
      first_diff = string.format("run %d new (%s,%s,%s,%s,%s,%s) old (%s,%s,%s,%s,%s,%s)", run,
        tostring(a[1]), tostring(a[2]), tostring(a[3]), tostring(a[4]), tostring(a[5]), tostring(a[6]),
        tostring(b[1]), tostring(b[2]), tostring(b[3]), tostring(b[4]), tostring(b[5]), tostring(b[6]))
    end
    if a[1] then picked = picked + 1 end
    -- The cached pick's first call is the full pick.
    st._pff = { carry = 3 }
    local c = { PF.pick_cached(st, w, info(), tx, ty, tx, ty, sr, band, NOEX, nil, false) }
    for i = 1, 6 do if c[i] ~= a[i] then ok = false end end
    if not ok then same = same - 1 end
  end
  check(string.format("random inputs: pick and pick_cached = the full sort pick (%d runs)", runs),
        same == runs, first_diff or (same .. "/" .. runs))
  check("  most runs found a tile", picked > runs / 2, picked)
  check("  some runs found no tile in the best 8", picked < runs, picked)
  cpf.influence_at, builder.place_tile_valid = old_inf, old_valid
  PLACEABLE = function() return true end

  -- The cache. Count full picks by wrapping PF.pick.
  check("PICK_CACHE_TICKS = 25, move 2 tiles",
        C.PLACE_FRONT_FALLBACK_PICK_CACHE_TICKS == 25 and PF.PICK_CACHE_MOVE_TILES == 2)
  local real_pick, n_pick = PF.pick, 0
  PF.pick = function(...) n_pick = n_pick + 1; return real_pick(...) end
  local st = new_state(30000)
  st._pff = { carry = 3 }
  local w = world()
  local function pc(o)
    o = o or {}
    local x, y = o.tx or TMX, o.ty or TMY
    return PF.pick_cached(st, w, info({ carry = o.carry }), x, y, o.sx or TMX, o.sy or TMY, 12,
                          o.band or 2, NOEX, nil, false)
  end
  local mx, my = pc()
  check("cache: first call picks (150,128)", n_pick == 1 and mx == 150 and my == 128, n_pick)
  st.tick = 30024
  mx, my = pc()
  check("cache: reused 24 ticks later", n_pick == 1 and mx == 150 and my == 128, n_pick)
  st.tick = 30025
  pc()
  check("cache: picks again at 25 ticks", n_pick == 2, n_pick)
  pc({ band = 4 })
  check("cache: band change picks again", n_pick == 3, n_pick)
  pc({ band = 4 })
  check("  same band: reused", n_pick == 3, n_pick)
  pc({ band = 4, carry = 2 })
  check("cache: carry change picks again", n_pick == 4, n_pick)
  pc({ band = 4, carry = 2, tx = TMX, ty = TMY + 2 })
  check("  tank moved 2 tiles: reused", n_pick == 4, n_pick)
  local _, _, _, td = pc({ band = 4, carry = 2, tx = TMX, ty = TMY + 2 })
  check("  reused tile: tank distance from the tank now", math.abs(td - math.sqrt(36 + 4)) < 1e-9, td)
  mx, my = pc({ band = 4, carry = 2, tx = TMX, ty = TMY + 3 })
  check("cache: tank moved 3 tiles picks again, new tile (150,131)",
        n_pick == 5 and mx == 150 and my == 131, n_pick .. " " .. tostring(mx) .. "," .. tostring(my))
  pc({ band = 4, carry = 2, tx = TMX, ty = TMY + 3, sx = TMX + 1 })
  check("cache: scan square centre change picks again", n_pick == 6, n_pick)
  -- The cached tile turns invalid.
  builder.place_tile_valid = function(_, _, x, y) return not (x == 150 and y == 131) end
  mx, my = pc({ band = 4, carry = 2, tx = TMX, ty = TMY + 3, sx = TMX + 1 })
  check("cache: cached tile invalid picks again, not (150,131)",
        n_pick == 7 and mx and not (mx == 150 and my == 131), n_pick .. " " .. tostring(mx) .. "," .. tostring(my))
  builder.place_tile_valid = old_valid
  -- An enemy tank comes within 5 tiles of the cached tile.
  local kx, ky = mx, my
  pc({ band = 4, carry = 2, tx = TMX, ty = TMY + 3, sx = TMX + 1 })
  check("  valid again: reused", n_pick == 7, n_pick)
  st.perc.enemy_tanks = { { mx = kx - 2, my = ky } }
  mx, my = pc({ band = 4, carry = 2, tx = TMX, ty = TMY + 3, sx = TMX + 1 })
  check("cache: enemy tank 2 tiles from the cached tile picks again, tile >= 5 from it",
        n_pick == 8 and mx and U.edist(mx, my, kx - 2, ky) >= 5, n_pick)
  st.perc.enemy_tanks = { { mx = 120, my = 128 } }
  -- A hostile pill comes in range of the cached tile.
  kx, ky = mx, my
  w.pills[1] = { mx = kx - 6, my = ky, owner = "hostile", health = 10 }
  mx, my = pc({ band = 4, carry = 2, tx = TMX, ty = TMY + 3, sx = TMX + 1 })
  check("cache: hostile pill in range of the cached tile picks again",
        n_pick == 9 and not (mx == kx and my == ky), n_pick)
  w.pills[1] = nil
  -- A "no tile" result is cached too.
  st.tick = 31000
  PLACEABLE = function() return false end
  mx = pc()
  check("cache: no tile", n_pick == 10 and mx == nil, n_pick)
  PLACEABLE = function() return true end
  st.tick = 31010
  mx = pc()
  check("  no tile result reused within 25 ticks", n_pick == 10 and mx == nil, n_pick)
  st.tick = 31025
  mx = pc()
  check("  picks again at 25 ticks", n_pick == 11 and mx ~= nil, n_pick)
  PF.pick = real_pick
end

-- ── 10. C.PLACE_FALLBACK_SPACING ─────────────────────────────────────────
-- Bug fix 2026-12-05 (Andrew): the step 1 pick placed pills right beside our
-- own pills ((131,131), (136,129): a pack of 6 around (137,129)). Knob on: a
-- tile >= the scorer's spacing value (Manhattan) from every live friendly /
-- allied pill wins over every closer tile; none spaced -> the largest
-- nearest-pill distance wins. Step 2 panic builds do not change.
print("10. pick: friendly pill spacing")
do
  -- The fixed-tile checks below use Manhattan distances: C.RANGE_EUCLID
  -- off for them. The knob-on (straight line) picks are checked after them.
  local sv_range_euclid = C.RANGE_EUCLID
  C.RANGE_EUCLID = false
  local NOEX = function() return false end
  local function pk(w, o)
    o = o or {}
    local st = new_state(30500)
    return PF.pick(st, w, info(), TMX, TMY, TMX, TMY, 12, o.band or 2, NOEX, nil, false)
  end
  local function xy(x, y) return tostring(x) .. "," .. tostring(y) end
  check("default PLACE_FALLBACK_SPACING = true", C.PLACE_FALLBACK_SPACING == true)
  check("PRESETS.keel PLACE_FALLBACK_SPACING = false", C.PRESETS.keel.PLACE_FALLBACK_SPACING == false)
  check("PRESETS.mast PLACE_FALLBACK_SPACING = false", C.PRESETS.mast.PLACE_FALLBACK_SPACING == false)
  check("spacing = STRATEGIC_PLACE_PILL_SPACING (5) off turtle", PF.spacing() == 5, PF.spacing())

  -- A friendly pill at (151,128), next to the old pick (150,128). The
  -- spaced tiles nearest our tank: (150,124) / (150,132) (Manhattan 5),
  -- tie on tank distance, the lower row wins.
  local fp = { [1] = { mx = 151, my = 128, owner = "friendly", health = 15 } }
  local px, py, pd, ptd, nb, nu, sd, sc = pk(world(fp))
  check("pill next to the nearest tile: spaced tile (150,124) wins", px == 150 and py == 124, xy(px, py))
  check("  depth 0, own pill distance 5, class 0", pd == 0 and sd == 5 and sc == 0,
        tostring(pd) .. " " .. tostring(sd) .. " " .. tostring(sc))
  -- No own pill: the old pick, class 0, distance none.
  px, py, pd, ptd, nb, nu, sd, sc = pk(world())
  check("no own pill: old pick (150,128), class 0", px == 150 and py == 128 and sc == 0 and sd == math.huge,
        xy(px, py))
  -- An allied pill counts; a dead one, a carried one and a hostile one do not.
  px, py = pk(world({ [1] = { mx = 151, my = 128, owner = "allied", health = 15 } }))
  check("allied pill counts: (150,124)", px == 150 and py == 124, xy(px, py))
  px, py = pk(world({ [1] = { mx = 151, my = 128, owner = "friendly", health = 0 } }))
  check("dead friendly pill: (150,128)", px == 150 and py == 128, xy(px, py))
  px, py = pk(world({ [1] = { mx = 151, my = 128, owner = "friendly", health = 15, in_tank = true } }))
  check("friendly pill in a tank: (150,128)", px == 150 and py == 128, xy(px, py))

  -- No spaced tile: only x 150..151, y 126..130 placeable, own pills at
  -- (150,125) and (150,131). Best distance: (151,128) at 4 (depth 1) beats
  -- the old pick (150,128) at 3 (depth 0).
  PLACEABLE = function(x, y) return x >= 150 and x <= 151 and y >= 126 and y <= 130 end
  local dense = world({ [1] = { mx = 150, my = 125, owner = "friendly", health = 15 },
                        [2] = { mx = 150, my = 131, owner = "friendly", health = 15 } })
  px, py, pd, ptd, nb, nu, sd, sc = pk(dense)
  check("no spaced tile: largest distance (151,128) wins", px == 151 and py == 128, xy(px, py))
  check("  depth 1, distance 4, class 1", pd == 1 and sd == 4 and sc == 1,
        tostring(pd) .. " " .. tostring(sd) .. " " .. tostring(sc))
  -- Two tiles at the same largest distance: depth first. Pills at
  -- (150,125) only: (150,130) and (151,129) are both 5 -> spaced; both
  -- spaced, depth 0 (150,130) wins over depth 1.
  px, py = pk(world({ [1] = { mx = 150, my = 125, owner = "friendly", health = 15 } }))
  check("spaced tiles: depth first (150,130)", px == 150 and py == 130, xy(px, py))
  -- Knob off: the old pick, six return values.
  C.PLACE_FALLBACK_SPACING = false
  local r6 = { pk(dense) }
  check("knob off, dense pills: old pick (150,128)", r6[1] == 150 and r6[2] == 128, xy(r6[1], r6[2]))
  check("  no spacing return values", r6[7] == nil and r6[8] == nil)
  PLACEABLE = function() return true end
  px, py = pk(world(fp))
  check("knob off, pill next to (150,128): old pick (150,128)", px == 150 and py == 128, xy(px, py))
  C.PLACE_FALLBACK_SPACING = true

  -- Turtle mode: the scorer's PILL_PLACE_TURTLE_SPACING (2).
  C.PILL_PLACE_TURTLE = true
  px, py = pk(world(fp))
  check("turtle: spacing 2, (150,127) wins", PF.spacing() == 2 and px == 150 and py == 127, xy(px, py))
  C.PILL_PLACE_TURTLE = false

  -- The step 1 log line: spacing fields appended at the end (knob on only).
  LOG = {}
  local r = fallback_at(world(fp))
  check("full eval: fallback row at (150,124)", r and r.goal.mx == 150 and r.goal.my == 124,
        r and xy(r.goal.mx, r.goal.my))
  if HAS_PRINT2 then
    check("  log ends own_pill_d=5 spacing=5 class=0",
          logged("^PLACE_FALLBACK t=30500 step=1 band=2 carry=3 front_fail_ticks=500 pick=%(150,124%) why=closest_to_front depth=0 tank_d=7%.2 band_tiles=%d+ unsafe=0 own_pill_d=5 spacing=5 class=0$") ~= nil,
          LOG[#LOG])
  end
  LOG = {}
  r = fallback_at(world())
  if HAS_PRINT2 then
    check("  no own pill: own_pill_d=none", logged("own_pill_d=none spacing=5 class=0$") ~= nil, LOG[#LOG])
  end
  C.PLACE_FALLBACK_SPACING = false
  LOG = {}
  r = fallback_at(world(fp))
  check("knob off: full eval old pick (150,128)", r and r.goal.mx == 150 and r.goal.my == 128,
        r and xy(r.goal.mx, r.goal.my))
  if HAS_PRINT2 then
    check("  knob off log: no spacing fields",
          logged("^PLACE_FALLBACK t=30500 step=1 .*unsafe=0$") ~= nil and logged("own_pill_d") == nil, LOG[#LOG])
  end
  C.PLACE_FALLBACK_SPACING = true

  -- The cache: first pick is the full pick (spacing applied); a new own
  -- pill beside a cached spaced tile makes it pick again.
  local real_pick, n_pick = PF.pick, 0
  PF.pick = function(...) n_pick = n_pick + 1; return real_pick(...) end
  local st = new_state(30000)
  st._pff = { carry = 3 }
  local w = world({ [1] = { mx = 151, my = 128, owner = "friendly", health = 15 } })
  local function pc()
    return PF.pick_cached(st, w, info(), TMX, TMY, TMX, TMY, 12, 2, NOEX, nil, false)
  end
  local cx, cy, _, _, _, _, csd, csc = pc()
  check("cache: first call is the spaced pick (150,124)", n_pick == 1 and cx == 150 and cy == 124,
        xy(cx, cy))
  st.tick = 30010
  cx, cy, _, _, _, _, csd, csc = pc()
  check("  reused, spacing values kept", n_pick == 1 and cx == 150 and cy == 124 and csd == 5 and csc == 0,
        n_pick .. " " .. tostring(csd))
  w.pills[2] = { mx = 150, my = 123, owner = "friendly", health = 15 }
  st.tick = 30020
  cx, cy = pc()
  check("  own pill placed beside the cached tile: picks again, new tile spaced",
        n_pick == 2 and not (cx == 150 and cy == 124), n_pick .. " " .. xy(cx, cy))
  PF.pick = real_pick

  -- C.RANGE_EUCLID on: the spacing distance is the straight line.
  -- Pill at (151,128): (150,124) is sqrt(17) = 4.12 < 5 (not spaced);
  -- (150,123) / (150,133) are sqrt(26) = 5.10 (spaced), lower row wins.
  C.RANGE_EUCLID = true
  px, py, pd, ptd, nb, nu, sd, sc = pk(world(fp))
  check("RANGE_EUCLID on: spaced tile (150,123) wins", px == 150 and py == 123, xy(px, py))
  check("  depth 0, own pill distance sqrt(26), class 0",
        pd == 0 and math.abs(sd - math.sqrt(26)) < 1e-9 and sc == 0,
        tostring(pd) .. " " .. tostring(sd) .. " " .. tostring(sc))
  C.PILL_PLACE_TURTLE = true
  px, py = pk(world(fp))
  check("RANGE_EUCLID on, turtle: spacing 2, (150,126) wins (sqrt(5) >= 2)",
        PF.spacing() == 2 and px == 150 and py == 126, xy(px, py))
  C.PILL_PLACE_TURTLE = false
  C.RANGE_EUCLID = sv_range_euclid

  -- Random inputs: the running best 8 (with the spacing key) = a full sort
  -- on (class, -distance for class 1, depth, tank distance, row, column);
  -- knob off with own pills = knob on with those pills removed.
  local function ref_pick(state, wd, inf, tmx, tmy, sq_r, band)
    local pills, own = {}, {}
    for _, p in pairs(wd.pills or {}) do
      if not p.in_tank and (p.health or 0) > 0 and p.mx then
        if p.owner == "hostile" or p.owner == "neutral" then pills[#pills + 1] = p
        elseif p.owner == "friendly" or p.owner == "allied" then own[#own + 1] = p end
      end
    end
    local gap = PF.spacing()
    local cands = {}
    for dy = -sq_r, sq_r do
      for dx = -sq_r, sq_r do
        local cx2, cy2 = U.mclamp(tmx + dx), U.mclamp(tmy + dy)
        if U.is_placeable(cx2, cy2, wd) then
          local d = PF.depth(cx2, cy2, band)
          if d and not PF.unsafe(cx2, cy2, state.perc.enemy_tanks, pills) then
            local pd2 = math.huge
            for _, p in ipairs(own) do pd2 = math.min(pd2, U.rdist(cx2, cy2, p.mx, p.my)) end
            local c, k = 0, 0
            if pd2 < gap then c, k = 1, -pd2 end
            local ex, ey = cx2 - tmx, cy2 - tmy
            cands[#cands + 1] = { cx2, cy2, d, ex * ex + ey * ey, c, k }
          end
        end
      end
    end
    table.sort(cands, function(a, b)
      if a[5] ~= b[5] then return a[5] < b[5] end
      if a[6] ~= b[6] then return a[6] < b[6] end
      if a[3] ~= b[3] then return a[3] < b[3] end
      if a[4] ~= b[4] then return a[4] < b[4] end
      if a[2] ~= b[2] then return a[2] < b[2] end
      return a[1] < b[1]
    end)
    for i = 1, math.min(#cands, 8) do
      local c = cands[i]
      if builder.place_tile_valid(inf, wd, c[1], c[2]) then return c[1], c[2], c[3] end
    end
    return nil
  end
  local old_inf, old_valid = cpf.influence_at, builder.place_tile_valid
  math.randomseed(4242)
  local runs, same, same_off, class1, picked = 500, 0, 0, 0, 0
  local first_diff
  for run = 1, runs do
    local fx = {}
    for y = 100, 160 do fx[y] = 146 + math.random(0, 6) end
    cpf.influence_at = function(x, y) return (x < (fx[y] or 150)) and -30 or 20 end
    local hole, bad = {}, {}
    for _ = 1, math.random(0, 120) do hole[math.random(138, 170) * 256 + math.random(110, 146)] = true end
    local pbad = math.random() * 0.9
    for x = 130, 175 do
      for y = 100, 160 do
        if math.random() < pbad then bad[x * 256 + y] = true end
      end
    end
    PLACEABLE = function(x, y) return not hole[x * 256 + y] end
    builder.place_tile_valid = function(_, _, x, y) return not bad[x * 256 + y] end
    local st2 = new_state(30000)
    for _ = 1, math.random(0, 2) do
      st2.perc.enemy_tanks[#st2.perc.enemy_tanks + 1] = { mx = math.random(140, 168), my = math.random(112, 144) }
    end
    local pl, plh = {}, {}
    for i = 1, math.random(0, 2) do
      pl[i] = { mx = math.random(132, 146), my = math.random(112, 144), owner = "hostile", health = 10 }
      plh[i] = pl[i]
    end
    local tx, ty = math.random(150, 162), math.random(118, 138)
    -- Own pills: none, a few, or a dense pack round the tank (class 1 runs).
    local np = ({ 0, 4, 12, 40, 90 })[math.random(1, 5)]
    for _ = 1, np do
      pl[#pl + 1] = { mx = tx + math.random(-12, 12), my = ty + math.random(-12, 12),
                      owner = (math.random() < 0.3) and "allied" or "friendly", health = 10 }
    end
    local wd = world(pl)
    local band = 2 * math.random(1, 4)
    local sr = math.random(10, 13)
    local a = { PF.pick(st2, wd, info(), tx, ty, tx, ty, sr, band, NOEX, nil, false) }
    local b = { ref_pick(st2, wd, info(), tx, ty, sr, band) }
    if a[1] == b[1] and a[2] == b[2] and a[3] == b[3] then same = same + 1
    elseif not first_diff then
      first_diff = string.format("run %d new (%s,%s d%s) ref (%s,%s d%s)", run,
        tostring(a[1]), tostring(a[2]), tostring(a[3]), tostring(b[1]), tostring(b[2]), tostring(b[3]))
    end
    if a[1] then picked = picked + 1 end
    if a[8] == 1 then class1 = class1 + 1 end
    C.PLACE_FALLBACK_SPACING = false
    local o = { PF.pick(st2, wd, info(), tx, ty, tx, ty, sr, band, NOEX, nil, false) }
    C.PLACE_FALLBACK_SPACING = true
    local n = { PF.pick(st2, world(plh), info(), tx, ty, tx, ty, sr, band, NOEX, nil, false) }
    local ok = true
    for i = 1, 6 do if o[i] ~= n[i] then ok = false end end
    if o[7] ~= nil then ok = false end
    if ok then same_off = same_off + 1 end
  end
  check(string.format("random inputs: spaced pick = full sort with spacing key (%d runs)", runs),
        same == runs, first_diff or (same .. "/" .. runs))
  check("  some runs picked a tile, some a class 1 tile", picked > runs / 2 and class1 > 0,
        picked .. " " .. class1)
  check("random inputs: knob off ignores own pills (the old pick)", same_off == runs, same_off)
  cpf.influence_at, builder.place_tile_valid = old_inf, old_valid
  PLACEABLE = function() return true end
end

-- ── 10b. step 2 panic builds are unchanged by PLACE_FALLBACK_SPACING ─────
-- Andrew 2026-12-05: panic builds are exempt. An own pill right beside the
-- guard spot (160,131): the band-8 panic and the low-armour panic give the
-- same rows and the same step 2 log lines, knob on and off.
print("10b. panic steps unchanged by the spacing knob")
do
  local fw = function()
    return world({ [1] = { mx = 160, my = 132, owner = "friendly", health = 15 } })
  end
  local function run_panics(on)
    C.PLACE_FALLBACK_SPACING = on
    local out = {}
    LOG = {}
    floor(HIGH_FLOOR)
    PLACEABLE = function(x) return x >= 159 end
    local st = new_state(30000)
    ev(st, fw())
    local r = run_to(st, fw(), 31250)
    out[#out + 1] = r and string.format("%d,%d,%s,%s", r.goal.mx, r.goal.my, tostring(r.cost),
                                      tostring(r.goal._place_fallback_panic)) or "nil"
    PLACEABLE = function() return true end
    local LA = { armour = 15, carry = 2 }
    st = new_state(30000)
    ev(st, fw(), LA)
    local first
    while st.tick < 31600 do
      st.tick = st.tick + 50
      local rr = ev(st, fw(), LA)
      if rr and rr.goal._place_fallback_panic then
        first = string.format("%d@%d,%d,%s", st.tick, rr.goal.mx, rr.goal.my, tostring(rr.cost)); break
      end
    end
    out[#out + 1] = first or "nil"
    for _, s in ipairs(LOG) do
      if s:find("step=2") or s:find("LOW_ARMOUR_WAIT") then out[#out + 1] = s end
    end
    C.PLACE_FALLBACK_SPACING = true
    return table.concat(out, "\n")
  end
  local on, off = run_panics(true), run_panics(false)
  check("band-8 panic row at the guard spot (160,131), cost 1", on:find("^160,131,1,true\n") ~= nil, on)
  if HAS_PRINT2 then
    check("low-armour panic at t=31500 at the guard spot", on:find("\n31500@160,131,1\n") ~= nil, on)
  end
  check("panic rows and step 2 log lines: knob on = knob off", on == off, on .. "\n--\n" .. off)
end

-- ── C.PLACE_FALLBACK_FREE_CLOCK ──────────────────────────────────────────
print("free clock (PLACE_FALLBACK_FREE_CLOCK)")
do
  local PF = require("place_fallback")
  check("HELM on, cap 1500; mast / keel off",
        FREE_CLOCK_DEFAULT == true and C.PLACE_FALLBACK_BUSY_MAX_TICKS == 1500
        and C.PRESETS.mast.PLACE_FALLBACK_FREE_CLOCK == false
        and C.PRESETS.keel.PLACE_FALLBACK_FREE_CLOCK == false)
  floor(HIGH_FLOOR)
  -- First tick with a fallback row, one eval every 50 brain ticks.
  local function first(goal_at, opt_at, t_end)
    LOG = {}
    local st = new_state(30000)
    ev(st, nil, opt_at and opt_at(0))
    while st.tick < 30000 + t_end do
      local rel = st.tick + 50 - 30000
      st.goal = goal_at and goal_at(rel) or nil
      st.tick = st.tick + 50
      local r = ev(st, nil, opt_at and opt_at(rel))
      if r and r.goal._place_fallback then return rel, st end
    end
    return nil, st
  end
  local function busy_to(kind, t)
    return function(rel) return rel <= t and { kind = kind, mx = 1, my = 1 } or nil end
  end
  C.PLACE_FALLBACK_FREE_CLOCK = false
  check("off: refuel for 400 ticks counts, fallback at 500", first(busy_to("refuel_at_base", 400), nil, 3000) == 500)
  C.PLACE_FALLBACK_FREE_CLOCK = true
  check("on, never busy: fallback at 500 as before", first(nil, nil, 3000) == 500)
  for _, k in ipairs{ "refuel_at_base", "flee_to_base", "attack_pill", "capture_pill", "take_cover", "repair_pill" } do
    local t = first(busy_to(k, 400), nil, 3000)
    check("on: 400 ticks of " .. k .. " do not count, fallback at 900", t == 900, t)
  end
  local t = first(busy_to("explore", 400), nil, 3000)
  check("on: explore is free time, fallback at 500", t == 500, t)
  t = first(busy_to("refuel_at_base", 9999), nil, 4000)
  check("on: always busy, the pause stops at 1500, fallback at 2000", t == 2000, t)
  t = first(nil, function(rel) return { man = rel > 0 and rel <= 400 and C.LGM_MOVING or nil } end, 3000)
  -- The scan is not reached while he is out, so the first tick back is held too.
  check("on: builder out for 400 ticks does not count", t == 900 or t == 950, t)
  local _, st = first(busy_to("refuel_at_base", 400), nil, 500)
  st.goal = { kind = "place_pill_strategic", mx = 1, my = 1 }
  st.tick = st.tick + 50
  ev(st)
  st.goal = nil
  check("a front try resets the clock and the busy total", st._pff.busy == 0, st._pff.busy)
  if HAS_PRINT2 then
    first(busy_to("refuel_at_base", 400), nil, 600)
    check("log: paused, then runs", logged("PLACE_FALLBACK_CLOCK t=30050 paused why=refuel_at_base") ~= nil
          and logged("PLACE_FALLBACK_CLOCK t=30450 runs") ~= nil, LOG[1])
  end
  C.PLACE_FALLBACK_FREE_CLOCK = false
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
