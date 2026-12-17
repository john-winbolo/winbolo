-- =========================================================================
-- test_place_pill_line.lua -- standalone unit tests (2026-12-05) for
-- C.PLACE_SCAN_PILL_LINE (place_line.lua + the eval_place_pill_strategic
-- hook in goals.lua):
--   * knobs: default true, PRESETS.mast / PRESETS.keel false
--   * knob off: no second scan, the module is never loaded (PLACE_NO_SPOT)
--   * band far from the tank: the second square gives a front spot
--   * band near the tank: near_tank skip, same row as knob off
--   * no band: no_band skip
--   * team utility rule: skip (carry 1, team_util <= target), allow cases
--   * war zone centre: the band tile nearest the war zone midpoint
--   * a micro bench of one eval, knob on and off
-- No engine: influence is a stub (x < 150 enemy -30, x >= 150 ours +20), so
-- the band (our side of the front line) is the x = 150 column.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_place_pill_line.lua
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
C.PP_UTIL_PER_PILLS = 0   -- 2026-12-10: this file needs no utility reserve (ceil(total / 8): test_pp_util_per_pills.lua)
C.PLACE_STRATEGIC_V2 = false   -- 2026-12-06: this file tests the old placement scan (knob on: test_place_strategic_v2.lua)
C.PLACE_FRONT_NEAR_CHEB = false   -- 2026-12-13: the band is the x = 150 column only; with it on, x = 151 is front too and wins (test_place_front_near_cheb.lua)
local U       = require("util")
local cpf     = require("cpathfinder")
local threat  = require("threat")
local PP      = require("pill_portfolio")
local danger  = require("danger")
local squad   = require("squad")
local builder = require("builder")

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

-- ── 0. knobs (before any test changes them) ──────────────────────────────
print("0. knobs")
check("default PLACE_SCAN_PILL_LINE = true", C.PLACE_SCAN_PILL_LINE == true)
check("PRESETS.keel PLACE_SCAN_PILL_LINE = false", C.PRESETS.keel.PLACE_SCAN_PILL_LINE == false)
check("PRESETS.mast PLACE_SCAN_PILL_LINE = false", C.PRESETS.mast.PLACE_SCAN_PILL_LINE == false)

-- ── Engine stand-ins ─────────────────────────────────────────────────────
cpf.influence_at   = function(x, y) return (x < 150) and -30 or 20 end
cpf.smart_cost_dij_only = function() return 10 end
U.is_placeable     = function() return true end
U.los_coverage     = function() return 0 end
U.ttype            = function() return 4 end
U.ttype_peek       = function() return 4 end   -- PLACE_SUPPORT_TERMS reads terrain (all road)
threat.at          = function() return 0 end
threat.coverage_at = function() return 0 end
threat.pill_at     = function() return 0 end
danger.should_panic_build = function() return false, 0, "test" end
squad.blitz_shot_lines = function() return nil end
builder.place_tile_valid = function() return true end
_G.cpf_dijkstra_lookup_by_kind = function() return 20 end
_G.cpf_estimate_tank_travel_ticks = function() return 50 end
_G.cpf_lgm_travel_ticks_map = function() return 10 end
_G.KIND_NORMAL = 0

local G = require("goals")

C.BLITZ_NO_BUILD_ACTIVE    = false
C.PLACE_PILL_MAN_PATH_SAFE = false
C.PLACE_PILL_BEHIND_ONLY   = false
C.FOCUS_SPIKE_BASE_RULE = false
C.FOCUS_SPIKE_PILL_RULE = false
C.FOCUS_SPIKE_PAIR      = "off"
C.FOCUS_SPIKE_ENABLED   = false
C.PILL_PLACE_TURTLE     = false
C.PLACE_FRONT_FALLBACK  = false
C.STRATEGIC_PLACE_MIN_SCORE       = -1e9
C.STRATEGIC_PLACE_MIN_SCORE_FLOOR = -1e9
PP.set_targets(0, 1, 0, 0, "test")         -- every pill is wanted as front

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

local TMX, TMY = 180, 128          -- deep in our ground: band x=150 is 30 away
local function info(o)
  o = o or {}
  return { tankx = (o.tx or TMX) * 256 + 128, tanky = TMY * 256 + 128,
           carried_pills = o.carry or 1, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, shells = 40, trees = 40, mines = 0, player_number = 0 }
end
local function new_state(t) return { tick = t or 30000, perc = { enemy_tanks = {} } } end
-- pills: [1] our carried pill (in a tank: utility, so PLACE_HOLD_UTIL lets a
-- one-pill carry through), [2] a hostile pill at (145,128): the band tiles
-- within 8 are (150, 122..134).
local function world(extra)
  local w = { pills = {
      [1] = { owner = "friendly", in_tank = true, health = 0, mx = TMX, my = TMY },
      [2] = { owner = "hostile", mx = 145, my = 128, health = 15 },
    }, bases = {}, pill_at = {}, base_at = {} }
  for k, v in pairs(extra or {}) do w.pills[k] = v end
  return w
end
local function ev(st, w, o)
  local tx = (o and o.tx) or TMX
  local ok, r = pcall(eval_pps, st, w or world(), info(o), tx, TMY, false, 40, nil)
  if not ok then print("    eval error: " .. tostring(r)); return nil end
  return r
end
local function logged(pat)
  for _, s in ipairs(LOG) do if s:find(pat) then return s end end
  return nil
end

-- ── 1. knob off ──────────────────────────────────────────────────────────
print("1. knob off")
do
  C.PLACE_SCAN_PILL_LINE = false
  LOG = {}
  local st = new_state()
  local r = ev(st)
  check("knob off: no row (tank square has no front tile)", r == nil, r and (r.goal.mx .. "," .. r.goal.my))
  if HAS_PRINT2 then
    check("knob off: PLACE_NO_SPOT", logged("^PLACE_NO_SPOT") ~= nil)
  end
  check("knob off: no PLACE_LINE_SCAN log", logged("PLACE_LINE_SCAN") == nil)
  check("knob off: place_line.lua never loaded", package.loaded["place_line"] == nil)
  check("knob off: no box", st._pls_box == nil)
  C.PLACE_SCAN_PILL_LINE = true
end

-- ── 2. band far from the tank: the second square gives a spot ────────────
print("2. band far from the tank")
do
  LOG = {}
  local st = new_state()
  local r = ev(st)
  check("row offered", r ~= nil and r.goal.kind == "place_pill_strategic", r)
  check("  spot on the band (x=150, y 122..134)",
        r and r.goal.mx == 150 and r.goal.my >= 122 and r.goal.my <= 134,
        r and (r.goal.mx .. "," .. r.goal.my))
  local s = logged("^PLACE_LINE_SCAN t=30000 centre=%(150,128%) tank_dist=30 R=12 best=%(150,%d+%)")
  if HAS_PRINT2 then
    check("  PLACE_LINE_SCAN log", s ~= nil, LOG[#LOG])
    check("  beats_tank_square=yes", s and s:find("beats_tank_square=yes") ~= nil, s)
  end
  check("  box = (138..162, 116..140)", st._pls_box and st._pls_box.x0 == 138 and st._pls_box.x1 == 162
        and st._pls_box.y0 == 116 and st._pls_box.y1 == 140)
  local n = #LOG
  st.tick = 30050
  ev(st)
  check("  same centre / best: no second log line", logged("PLACE_LINE_SCAN t=30050") == nil, LOG[#LOG])
  -- the capacity clamp: R = place_r for the second square too
  st = new_state()
  st._capacity = { place_r = 6 }
  st._bench_row = { sets = { place_r = 6 } }
  LOG = {}
  r = ev(st)
  check("capacity place_r 6: box R 6 (144..156)", st._pls_box and st._pls_box.x0 == 144
        and st._pls_box.x1 == 156 and st._pls_box.r == 6, st._pls_box and st._pls_box.r)
  check("  still a band spot", r and r.goal.mx == 150, r and r.goal.mx)
end

-- ── 3. band near the tank: no second square ──────────────────────────────
print("3. near tank")
do
  LOG = {}
  local st = new_state()
  local r = ev(st, nil, { tx = 160 })
  if HAS_PRINT2 then
    check("tank at 160: near_tank skip",
          logged("^PLACE_LINE_SCAN_SKIP t=30000 why=near_tank centre=%(150,128%) tank_dist=10 R=12") ~= nil, LOG[#LOG])
  end
  check("  no box", st._pls_box == nil)
  C.PLACE_SCAN_PILL_LINE = false
  local st2 = new_state()
  local r2 = ev(st2, nil, { tx = 160 })
  C.PLACE_SCAN_PILL_LINE = true
  check("  same row as knob off", r and r2 and r.goal.mx == r2.goal.mx and r.goal.my == r2.goal.my
        and r.cost == r2.cost, r and r.goal.mx)
end

-- ── 4. no band ───────────────────────────────────────────────────────────
print("4. no band")
do
  LOG = {}
  local st = new_state()
  local w = world()
  w.pills[2].mx = 100        -- no band tile within 8 of the target
  local r = ev(st, w)
  if HAS_PRINT2 then
    check("no_band skip", logged("^PLACE_LINE_SCAN_SKIP t=30000 why=no_band") ~= nil, LOG[#LOG])
  end
  check("  no row", r == nil)
end

-- ── 5. team utility rule ─────────────────────────────────────────────────
print("5. team utility rule")
local PL = require("place_line")
do
  PP.set_targets(0, 0.5, 0, 0.5, "test")
  -- carry 1, nothing else: total 1, utility target 1, team_util 1 -> skip
  LOG = {}
  local st = new_state()
  local w = { pills = { [2] = { owner = "hostile", mx = 145, my = 128, health = 15 } }, bases = {} }
  local box = PL.prep(st, w, info({ carry = 1 }), TMX, TMY, 12, nil, nil, nil)
  check("carry 1, team_util 1 <= target 1: skip", box == nil)
  if HAS_PRINT2 then
    check("  log why=team_util team_util=1 target=1 carry=1",
          logged("^PLACE_LINE_SCAN_SKIP t=30000 why=team_util team_util=1 target=1 carry=1") ~= nil, LOG[#LOG])
  end
  -- an ally carries 2 more: team_util 3, total 3, target 1 -> allowed
  w.pills[3] = { owner = "allied", in_tank = true, health = 0, mx = 1, my = 1 }
  w.pills[4] = { owner = "allied", in_tank = true, health = 0, mx = 1, my = 1 }
  w.pills[5] = { owner = "friendly", in_tank = true, health = 0, mx = 1, my = 1 }
  box = PL.prep(st, w, info({ carry = 1 }), TMX, TMY, 12, nil, nil, nil)
  check("ally carries 2: team_util 3 > target: allowed", box ~= nil and box.cx == 150 and box.cy == 128,
        box and (box.cx .. "," .. box.cy))
  -- carry 2, team_util <= target: allowed (the rule is for the last pill)
  w = { pills = { [2] = { owner = "hostile", mx = 145, my = 128, health = 15 } }, bases = {} }
  for i = 10, 13 do w.pills[i] = { owner = "friendly", mx = 200, my = 200 + i, health = 15 } end
  local tu, tot = PL.team_counts(w, 2)
  local ut = PP.targets(tot).utility
  check("  setup: carry 2, team_util " .. tu .. " <= target " .. ut, tu <= ut, tu .. "/" .. ut)
  box = PL.prep(st, w, info({ carry = 2 }), TMX, TMY, 12, nil, nil, nil)
  check("carry 2, team_util <= target: allowed", box ~= nil)
  PP.set_targets(0, 1, 0, 0, "test")
end

-- ── 6. war zone centre ───────────────────────────────────────────────────
print("6. war zone centre")
do
  -- hostile pills at (145,110) and (145,140); a friendly pill at (155,140)
  -- makes the war zone midpoint (150,140): the centre is the band tile
  -- nearest it, not the one nearest the tank.
  local w = { pills = {
      [2] = { owner = "hostile", mx = 145, my = 110, health = 15 },
      [3] = { owner = "hostile", mx = 145, my = 140, health = 15 },
    }, bases = {} }
  local cx, cy = PL.centre(w, nil, 150, 140)
  check("centre nearest the war zone (150,140)", cx == 150 and cy == 140, cx and (cx .. "," .. cy))
  cx, cy = PL.centre(w, nil, 180, 108)
  check("centre nearest the tank (180,108) -> (150,108)", cx == 150 and cy == 108, cx and (cx .. "," .. cy))
  -- the same answer as a full scan of every tile
  local function brute(px, py)
    local r2 = 64
    local bd, bx, by = math.huge
    for y = 1, 254 do for x = 1, 254 do
      local near = false
      for _, p in pairs(w.pills) do
        local dx, dy = p.mx - x, p.my - y
        if dx * dx + dy * dy <= r2 then near = true end
      end
      if near and cpf.influence_at(x, y) > 0 and PP.on_front_line(x, y) then
        local d = (x - px) ^ 2 + (y - py) ^ 2
        if d < bd then bd, bx, by = d, x, y end
      end
    end end
    return bx, by
  end
  local ok = true
  for _, p in ipairs({ { 180, 108 }, { 100, 100 }, { 150, 125 }, { 200, 200 }, { 20, 240 } }) do
    local ax, ay = PL.centre(w, nil, p[1], p[2])
    local bx, by = brute(p[1], p[2])
    if ax ~= bx or ay ~= by then ok = false; print("    mismatch at", p[1], p[2], ax, ay, bx, by) end
  end
  check("centre = full map scan (5 points)", ok)
end

-- ── 7. micro bench: one eval, knob on vs off ─────────────────────────────
print("7. micro bench")
do
  local function bench(on, n)
    C.PLACE_SCAN_PILL_LINE = on
    local st = new_state()
    local w = world()
    -- os.clock ticks in 1 ms steps on Windows: each sample is the mean of a
    -- batch of 50 evals.
    local ts = {}
    for i = 1, n do
      local t0 = os.clock()
      for j = 1, 50 do
        st.tick = 30000 + i * 50 + j
        ev(st, w)
      end
      ts[i] = (os.clock() - t0) * 1000 / 50
    end
    table.sort(ts)
    local s = 0
    for i = 1, n do s = s + ts[i] end
    return s / n, ts[math.floor(n * 0.95)], ts[n]
  end
  bench(true, 20); bench(false, 20)          -- warm the JIT
  local on_m, on_p, on_x = bench(true, 200)
  local of_m, of_p, of_x = bench(false, 200)
  C.PLACE_SCAN_PILL_LINE = true
  print(string.format("    knob off: mean %.3f ms  p95 %.3f  max %.3f", of_m, of_p, of_x))
  print(string.format("    knob on : mean %.3f ms  p95 %.3f  max %.3f", on_m, on_p, on_x))
  local t0 = os.clock()
  for i = 1, 1000 do PL.centre(world(), nil, TMX, TMY) end
  print(string.format("    centre search alone: %.4f ms per call", (os.clock() - t0)))
  check("bench ran", on_m > 0 and of_m > 0)
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
