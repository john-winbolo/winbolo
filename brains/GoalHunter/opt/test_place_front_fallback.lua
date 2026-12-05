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
-- No engine: influence is a stub (x < 150 enemy -30, x >= 150 ours +20), so
-- the front line is the x = 149 / 150 columns.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_place_front_fallback.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local LOG = {}
local function cap(s) LOG[#LOG + 1] = tostring(s) end
package.loaded["print2"] = cap
_G.print2 = cap

local C       = require("constants")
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
  check("  log line", s ~= nil, LOG[#LOG])
  local bands = {}
  for _, t in ipairs({ 30750, 31000, 31250, 31500 }) do
    r = run_to(st, world(), t)
    bands[#bands + 1] = r and r.goal._place_fallback or -1
  end
  check("band 4 / 6 / 8 / 8 at 15 / 20 / 25 / 30 s",
        bands[1] == 4 and bands[2] == 6 and bands[3] == 8 and bands[4] == 8, table.concat(bands, "/"))
  check("edge-triggered: one log per band change (2, 4, 6, 8 = 4)",
        count("^PLACE_FALLBACK t=") == 4, count("^PLACE_FALLBACK t="))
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
  check("  HOLD log", logged("^PLACE_FALLBACK_HOLD t=30500 step=1 band=2 carry=3 front_fail_ticks=500 why=no safe tile") ~= nil,
        LOG[#LOG])
  r = run_to(st, world(), 31200)
  check("band 6: still no row", r == nil, r)
  r = run_to(st, world(), 31250)
  check("band 8 (max) with no tile: panic row", r and r.goal._place_forced and r.goal._place_fallback_panic, r)
  check("  cost 1 at the guard spot (160,131)", r and r.cost == 1 and r.goal.mx == 160 and r.goal.my == 131)
  check("  log step=2 band=8", logged("^PLACE_FALLBACK t=31250 step=2 band=8 carry=3 .*pick=%(160,131%) why=band 8 max") ~= nil,
        LOG[#LOG])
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
  check("  wait log once", count("^PLACE_FALLBACK_LOW_ARMOUR_WAIT t=30000 armour=15 carry=2 wait_ticks=1500$") == 1,
        LOG[#LOG])
  local pr, pt = first_panic(st, 31500, LA)
  check("  first panic at t=31500 (1,500 ticks)", pr and pt == 31500, pt)
  check("  panic row cost 1, forced", pr and pr.cost == 1 and pr.goal._place_forced, pr)
  check("  wait log still once", count("PLACE_FALLBACK_LOW_ARMOUR_WAIT") == 1, count("PLACE_FALLBACK_LOW_ARMOUR_WAIT"))
  check("  fire log", logged("^PLACE_FALLBACK t=31500 step=2 band=8 carry=2 front_fail_ticks=1500 pick=%(160,131%) why=armour 15<=15 carry 2>=2 low since t=30000 %(wait 1500t%)$") ~= nil,
        LOG[#LOG])
  st.tick = st.tick + 50; ev(st, world(), LA)
  check("  fire log once (edge-triggered)", count("why=armour") == 1, count("why=armour"))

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
  check("  two wait logs (one per low spell)", count("PLACE_FALLBACK_LOW_ARMOUR_WAIT") >= 2,
        count("PLACE_FALLBACK_LOW_ARMOUR_WAIT"))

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
  -- An active attack_pill goal: the eval returns before the scan.
  st = new_state(30000)
  st.goal = { kind = "attack_pill", mx = 140, my = 128 }
  any = false
  while st.tick < 31000 do
    st.tick = st.tick + 50
    if ev(st) then any = true end
  end
  check("active attack_pill: no row (the scan never runs)", not any)
end

-- ── 7b. held time does not count on the front fail clock ────────────────
-- Peer review 2026-12-05: the clock kept running while the scan returned
-- before decide() (here: an attack_pill take), so the next scan after a
-- 30 s take was already deep in step 1.
print("7b. held time pauses the clock")
do
  LOG = {}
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

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
