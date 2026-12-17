-- =========================================================================
-- test_place_line_out_of_fire.lua -- standalone unit tests (2026-12-05) for
-- two placement fixes from debug session 20261205_131558_1_shakedown_bcb
-- bot1 t=19847 (tank on base (137,121), 2 pills; the pill line square sat
-- next to neutral pill #3 (131,130), so every line spot was in its fire):
--   A. C.PLACE_LINE_CENTRE_OUT_OF_FIRE (place_line.prep_extra + the
--      eval_place_pill_strategic hook): one more square around the band tile
--      out of live hostile / neutral pill fire. The old line square stays.
--   C. C.PLACE_SC9_EUCLID_FIRE: sc9 "in danger" = Euclidean <= PILL_FIRE_RANGE
--      to any live hostile / neutral pill, not Manhattan <= 7 to the nearest.
-- No engine: influence is a stub (x < 150 enemy -30, x >= 150 ours +20), so
-- the band (our side of the front line) is the x = 150 column.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_place_line_out_of_fire.lua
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
C.PLACE_STRATEGIC_V2 = false   -- 2026-12-06: this file tests the old placement scan (knob on: test_place_strategic_v2.lua)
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
for _, k in ipairs({ "PLACE_LINE_CENTRE_OUT_OF_FIRE", "PLACE_SC9_EUCLID_FIRE" }) do
  check(k .. " default true", C[k] == true, C[k])
  check("PRESETS.keel " .. k .. " = false", C.PRESETS.keel[k] == false, C.PRESETS.keel[k])
  check("PRESETS.mast " .. k .. " = false", C.PRESETS.mast[k] == false, C.PRESETS.mast[k])
end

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

local G  = require("goals")
local PL = require("place_line")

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
local function info()
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128,
           carried_pills = 2, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, shells = 40, trees = 40, mines = 0, player_number = 0 }
end
local function new_state(place_r)
  return { tick = 19847, perc = { enemy_tanks = {} },
           _capacity = { place_r = place_r or 2 } }
end
-- pills: [1] our carried pill (in a tank), plus the given ones; bases: the
-- given hostile bases (front targets that do not fire).
local function world(pills, bases)
  local w = { pills = { [1] = { owner = "friendly", in_tank = true, health = 0, mx = TMX, my = TMY } },
              bases = {}, pill_at = {}, base_at = {} }
  for k, p in pairs(pills or {}) do w.pills[k] = p end
  for k, b in pairs(bases or {}) do w.bases[k] = b end
  return w
end
local function hpill(x, y) return { owner = "hostile", mx = x, my = y, health = 15 } end
local function hbase(x, y) return { owner = "hostile", mx = x, my = y, armour = 9 } end
local function ev(st, w, only)
  local ok, r = pcall(eval_pps, st, w, info(), TMX, TMY, false, 40, only)
  if not ok then print("    eval error: " .. tostring(r)); return nil end
  return r
end
local function logged(pat)
  for _, s in ipairs(LOG) do if s:find(pat) then return s end end
  return nil
end

-- Case world: hostile pill (145,128) fires on band tiles (150, 122..134);
-- hostile base (145,140) adds band tiles (150, 134..146). Out of fire:
-- (150, 135..146). The tank point (180,128) is nearest (150,128) (in fire).
local function case_world() return world({ [2] = hpill(145, 128) }, { [1] = hbase(145, 140) }) end

-- ── 1. centre(): the fire filter ─────────────────────────────────────────
print("1. place_line.centre with and without the fire list")
do
  local w = case_world()
  local x, y = PL.centre(w, nil, TMX, TMY)
  check("no fire list: (150,128)", x == 150 and y == 128, x and (x .. "," .. y))
  x, y = PL.centre(w, nil, TMX, TMY, { { 145, 128 } })
  check("fire list: (150,135), first band tile out of fire", x == 150 and y == 135, x and (x .. "," .. y))
  x, y = PL.centre(w, nil, TMX, TMY, { { 145, 128 }, { 145, 140 } })
  check("every band tile in fire: nil", x == nil, x)
end

-- ── 2. knob off: line square only (the old rule) ─────────────────────────
print("2. knob off")
local old_goal
do
  C.PLACE_LINE_CENTRE_OUT_OF_FIRE = false
  LOG = {}
  local st = new_state()
  local r = ev(st, case_world())
  if HAS_PRINT2 then
    check("line scan centre (150,128)", logged("^PLACE_LINE_SCAN t=19847 centre=%(150,128%)") ~= nil, LOG[1])
  end
  check("no PLACE_LINE_EXTRA log", logged("PLACE_LINE_EXTRA") == nil)
  check("no extra box", st._pls_box and st._pls_box.extra == nil)
  check("winner in the line square (y 126..130)", r and r.goal.my >= 126 and r.goal.my <= 130,
        r and (r.goal.mx .. "," .. r.goal.my))
  old_goal = r and r.goal
  C.PLACE_LINE_CENTRE_OUT_OF_FIRE = true
end

-- ── 3. knob on: the extra square, both squares scored ────────────────────
print("3. knob on: extra square")
do
  LOG = {}
  local st = new_state()
  local r = ev(st, case_world())
  if HAS_PRINT2 then
    check("line scan centre unchanged (150,128)", logged("^PLACE_LINE_SCAN t=19847 centre=%(150,128%)") ~= nil)
    check("PLACE_LINE_EXTRA centre=(150,135)",
          logged("^PLACE_LINE_EXTRA t=19847 line=%(150,128%) centre=%(150,135%) R=2") ~= nil, logged("PLACE_LINE_EXTRA"))
  end
  local ex = st._pls_box and st._pls_box.extra
  check("extra box (148..152, 133..137)", ex and ex.x0 == 148 and ex.x1 == 152 and ex.y0 == 133 and ex.y1 == 137)
  check("winner in the extra square, out of fire", r and r.goal.my >= 133 and r.goal.my <= 137
        and (r.goal.mx - 145) ^ 2 + (r.goal.my - 128) ^ 2 > 64, r and (r.goal.mx .. "," .. r.goal.my))
  if HAS_PRINT2 then
    check("PLACE_LINE_EXTRA_BEST wins=yes", logged("^PLACE_LINE_EXTRA_BEST .* wins=yes") ~= nil, logged("EXTRA_BEST"))
  end
  check("knob off picked a different spot", old_goal and r and (old_goal.my ~= r.goal.my or old_goal.mx ~= r.goal.mx))
  -- The heatmap overlay shows the extra square (viz matches the scan).
  local ok, hm = pcall(G.get_strategic_place_heatmap, st, case_world(), info())
  check("heatmap runs", ok, hm)
  local function hm_has(x, y)
    return ok and type(hm) == "string" and hm:find("%f[%d]" .. x .. "[^%d]+" .. y .. "%f[^%d]") ~= nil
  end
  check("heatmap has an extra square tile (150,135)", hm_has(150, 135), ok and hm and hm:sub(1, 120))
  C.PLACE_LINE_CENTRE_OUT_OF_FIRE = false
  ok, hm = pcall(G.get_strategic_place_heatmap, st, case_world(), info())
  check("knob off: heatmap has no extra square tile", ok and not hm_has(150, 135))
  C.PLACE_LINE_CENTRE_OUT_OF_FIRE = true
end

-- ── 4. skips ─────────────────────────────────────────────────────────────
print("4. skips")
do
  -- Old centre already out of fire: the base at (145,128) makes the band, the
  -- pill at (130,128) fires on none of it.
  LOG = {}
  local st = new_state()
  ev(st, world({ [2] = hpill(130, 128) }, { [1] = hbase(145, 128) }))
  if HAS_PRINT2 then
    check("same_centre skip", logged("^PLACE_LINE_EXTRA_SKIP t=19847 line=%(150,128%) why=same_centre") ~= nil,
          logged("PLACE_LINE_EXTRA"))
  end
  check("  no extra box", st._pls_box and st._pls_box.extra == nil)
  -- R 12: the extra square (138..162, 123..147) is mostly in the line square.
  LOG = {}
  st = new_state(12)
  ev(st, case_world())
  if HAS_PRINT2 then
    check("overlap skip at R 12", logged("^PLACE_LINE_EXTRA_SKIP t=19847 line=%(150,128%) why=overlap centre=%(150,135%)") ~= nil,
          logged("PLACE_LINE_EXTRA"))
  end
  -- Every band tile in fire.
  LOG = {}
  st = new_state()
  ev(st, world({ [2] = hpill(145, 128) }))
  if HAS_PRINT2 then
    check("none_out_of_fire skip", logged("why=none_out_of_fire") ~= nil, logged("PLACE_LINE_EXTRA"))
  end
end

-- ── 5. sc9: Euclidean fire test ──────────────────────────────────────────
-- case_world: pill (145,128), base (145,140); tiles on the band column
-- x = 150. The knob moves sc9 from the sweet / far class to the danger class
-- (40 -> -80) only for tiles in Euclidean fire with Manhattan >= 8. Every
-- other term is the same, so the score delta is the sc9 delta.
print("5. sc9 Euclidean fire test")
-- The cases below use Manhattan pill distances (the sweet / far classes):
-- C.RANGE_EUCLID off. Section 5b runs the knob on.
local _range_euclid = C.RANGE_EUCLID
C.RANGE_EUCLID = false
do
  local w = case_world()
  local function score(x, y, on)
    C.PLACE_SC9_EUCLID_FIRE = on
    local s = ev(new_state(), w, { mx = x, my = y, sc7 = -1 })
    C.PLACE_SC9_EUCLID_FIRE = true
    return s
  end
  local cases = {
    { 150, 133, -120, "(+5,+5) Manhattan 10, Euclid 7.07: sweet -> danger" },
    { 150, 132, -120, "(+5,+4) Manhattan 9, Euclid 6.40: sweet -> danger" },
    { 150, 134, -120, "(+5,+6) Manhattan 11, Euclid 7.81: sweet -> danger" },
    { 150, 130,    0, "(+5,+2) Manhattan 7: danger both ways" },
    { 150, 135,    0, "(+5,+7) Manhattan 12, Euclid 8.60: out of fire both ways" },
  }
  for _, c in ipairs(cases) do
    local off, on = score(c[1], c[2], false), score(c[1], c[2], true)
    check(c[4] .. string.format(" delta %d", c[3]),
          off and on and math.abs((on - off) - c[3]) < 1e-6,
          off and on and (on - off) or tostring(off) .. "/" .. tostring(on))
  end
  -- A hostile pill carried in a tank (stale mx/my, health > 0) does not
  -- fire: (155,130) is Euclid 7.07 from (150,135) but must not make it "in
  -- danger". Manhattan 10 keeps the sweet class both ways: delta 0.
  w = case_world()
  w.pills[3] = { owner = "hostile", mx = 155, my = 130, health = 15, in_tank = true }
  local off, on = score(150, 135, false), score(150, 135, true)
  check("carried hostile pill (in_tank) at Euclid 7.07: not in fire, delta 0",
        off and on and math.abs(on - off) < 1e-6,
        off and on and (on - off) or tostring(off) .. "/" .. tostring(on))
end
C.RANGE_EUCLID = _range_euclid

-- ── 5b. sc9 with C.RANGE_EUCLID on ───────────────────────────────────────
-- The pill distance is straight line now. With PLACE_SC9_EUCLID_FIRE off,
-- danger is dist <= DANGER_RANGE (7), so 7.07 and 7.81 are not danger and
-- not in the sweet band (8..11): they get the far bonus. Knob on: in fire.
print("5b. sc9 with C.RANGE_EUCLID on")
do
  C.RANGE_EUCLID = true
  local w = case_world()
  local function score(x, y, on)
    C.PLACE_SC9_EUCLID_FIRE = on
    local s = ev(new_state(), w, { mx = x, my = y, sc7 = -1 })
    C.PLACE_SC9_EUCLID_FIRE = true
    return s
  end
  local far_to_danger = -(C.STRATEGIC_PLACE_ENEMY_PILL_DANGER_PEN + C.STRATEGIC_PLACE_ENEMY_PILL_FAR_BONUS)
  local cases = {
    { 150, 133, far_to_danger, "on: (+5,+5) 7.07: far -> danger" },
    { 150, 132, 0,             "on: (+5,+4) 6.40: danger both ways" },
    { 150, 134, far_to_danger, "on: (+5,+6) 7.81: far -> danger" },
    { 150, 135, 0,             "on: (+5,+7) 8.60: out of fire, sweet both ways" },
  }
  for _, c in ipairs(cases) do
    local off, on = score(c[1], c[2], false), score(c[1], c[2], true)
    check(c[4] .. string.format(" delta %d", c[3]),
          off and on and math.abs((on - off) - c[3]) < 1e-6,
          off and on and (on - off) or tostring(off) .. "/" .. tostring(on))
  end
  C.RANGE_EUCLID = _range_euclid
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
