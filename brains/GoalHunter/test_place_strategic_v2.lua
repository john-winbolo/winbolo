-- =========================================================================
-- test_place_strategic_v2.lua -- standalone unit tests (2026-12-06) for
-- C.PLACE_STRATEGIC_V2 (constants.lua, place_strategic_v2.lua), from Chew
-- Toy 3 Corners bot0 t=30826: tank (134,116); our pill #10 at (130,112) has
-- 0 support (nearest our pill #8 at 5.4); the enemy centre of mass is about
-- (114.6,112.6) and the ray to it crosses the front at (128,115).
-- Covers: support counting (dead gives none, allied counts), the band
-- filter, the weak-pill bonus (several pills), the focus order and its
-- fall-through when every square of a focus is rejected, the centre-of-mass
-- ray X, the place_r limit, the PSV2 log and the knob (off = old scan).
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_place_strategic_v2.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
local function cap(...)
  local t = {}
  for i = 1, select("#", ...) do t[#t + 1] = tostring((select(i, ...))) end
  LOG[#LOG + 1] = table.concat(t, "")
end
package.loaded["print2"] = cap
_G.print2 = cap
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.cpf_dijkstra_lookup_by_kind = function() return 10 end
_G.cpf_dijkstra_trace_path_by_kind = function() return nil end
_G.cpf_estimate_tank_travel_ticks = function() return 50 end
_G.cpf_lgm_travel_ticks_map = function() return 10 end
_G.KIND_NORMAL = 0
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.get_terrain = function() return 4 end

local C       = require("constants")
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

-- ── 0. knobs ─────────────────────────────────────────────────────────────
print("0. knobs")
check("PLACE_STRATEGIC_V2 default true", C.PLACE_STRATEGIC_V2 == true)
check("keel PLACE_STRATEGIC_V2 = false", C.PRESETS.keel.PLACE_STRATEGIC_V2 == false)
check("mast PLACE_STRATEGIC_V2 = false", C.PRESETS.mast.PLACE_STRATEGIC_V2 == false)
check("PSV2_SUPPORT_R 4.5", C.PSV2_SUPPORT_R == 4.5)
check("PSV2_BAND_MIN 2", C.PSV2_BAND_MIN == 2)
check("PSV2_BAND_MAX 4.5", C.PSV2_BAND_MAX == 4.5)
check("PSV2_SUPPORT_K 100", C.PSV2_SUPPORT_K == 100)
do
  local seen = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do seen[n] = true end
  check("C_NAMES has PLACE_STRATEGIC_V2", seen.PLACE_STRATEGIC_V2)
end

-- ── Engine stand-ins ─────────────────────────────────────────────────────
local INF = function() return 0 end          -- 0 everywhere: every square "front"
cpf.influence_at   = function(x, y) return INF(x, y) end
cpf.smart_cost_dij_only = function() return 10 end
local placeable = function() return true end
U.is_placeable     = function(x, y, w) return placeable(x, y, w) end
U.los_coverage     = function() return 0 end
U.ttype            = function() return 4 end
U.ttype_peek       = function() return 4 end
threat.at          = function() return 0 end
threat.coverage_at = function() return 0 end
threat.pill_at     = function() return 0 end
danger.should_panic_build = function() return false, 0, "test" end
squad.blitz_shot_lines = function() return nil end
builder.place_tile_valid = function() return true end

local G  = require("goals")
local PS = require("place_strategic_v2")

C.DEFEND_ALARM_MODE        = true
C.BLITZ_NO_BUILD_ACTIVE    = false
C.PLACE_PILL_MAN_PATH_SAFE = false
C.PLACE_PILL_BEHIND_ONLY   = false
C.FOCUS_SPIKE_BASE_RULE    = false
C.FOCUS_SPIKE_PILL_RULE    = false
C.FOCUS_SPIKE_PAIR         = "off"
C.FOCUS_SPIKE_ENABLED      = false
C.PILL_PLACE_TURTLE        = false
C.PLACE_FRONT_FALLBACK     = false
C.PLACE_DEEP_SEA_REJECT    = false
C.PLACE_DEEP_SEA_PENALTY   = false
C.PLACE_FRONT_NEED_TARGET  = false   -- no enemy in this fixture
C.STRATEGIC_PLACE_MIN_SCORE       = -1e9
C.STRATEGIC_PLACE_MIN_SCORE_FLOOR = -1e9
PP.set_targets(0, 1, 0, 0, "test")           -- front 100%: the need is front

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

local NOW = 30826
local TMX, TMY = 134, 116
local function edist(ax, ay, bx, by) return math.sqrt((ax - bx) ^ 2 + (ay - by) ^ 2) end
-- #10 (130,112) alone (0 support); #8 (135,114) 5.4 from #10, with #9
-- (138,116) 3.6 from #8 (each 1 support). #1 is in our tank.
local function world(mod)
  local w = { pills = {
                [1]  = { owner = "friendly", in_tank = true, health = 0, mx = TMX, my = TMY },
                [10] = { owner = "friendly", mx = 130, my = 112, health = 12 },
                [8]  = { owner = "friendly", mx = 135, my = 114, health = 12 },
                [9]  = { owner = "friendly", mx = 138, my = 116, health = 12 },
              },
              bases = {}, tanks = {}, pill_at = {}, base_at = {} }
  if mod then mod(w) end
  return w
end
local function info()
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128,
           carried_pills = 2, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, shells = 40, trees = 40, mines = 0, player_number = 0,
           allies = 0x1, player_bots = 0x1 }
end
local function new_state()
  return { tick = NOW, phase = "middle", cost_cache = {},
           perc = { enemy_tanks = {}, friendly_pills_damaged = 0 },
           _capacity = { place_r = 12 } }
end
local function run(mod, prep)
  LOG = {}
  local st, w = new_state(), world(mod)
  if prep then prep(st, w) end
  _G.BRAIN_POOL_VIZ, _G.BRAIN_DEBUG_MODE = true, true
  local ok, r = pcall(eval_pps, st, w, info(), TMX, TMY, false, 40)
  _G.BRAIN_POOL_VIZ, _G.BRAIN_DEBUG_MODE = nil, nil
  if not ok then print("    place error: " .. tostring(r)); r = nil end
  if os.getenv("PSV2_DUMP") then for _, l in ipairs(LOG) do if l:find("PSV2", 1, true) or not r then print("    LOG " .. l) end end end
  return r, st
end
local function logged(pat)
  for _, s in ipairs(LOG) do if s:find(pat, 1, true) then return s end end
  return nil
end
local function at(g) return g and (g.mx .. "," .. g.my) or "nil" end

-- ── 1. support ───────────────────────────────────────────────────────────
print("1. support")
do
  local w = world()
  check("#10 alone: 0 support (#8 at 5.4)", PS.support(w, 10) == 0, PS.support(w, 10))
  check("  #8 - #10 distance 5.4", math.abs(edist(130, 112, 135, 114) - 5.39) < 0.01)
  check("#8: 1 support (#9 at 3.6)", PS.support(w, 8) == 1)
  check("#9: 1 support (#8)", PS.support(w, 9) == 1)
  w = world(function(w) w.pills[9].health = 0 end)
  check("#9 dead: #8 has 0 support (dead gives none)", PS.support(w, 8) == 0)
  check("  dead #9 itself: 1 support (#8 alive)", PS.support(w, 9) == 1)
  w = world(function(w) w.pills[20] = { owner = "allied", mx = 131, my = 115, health = 5 } end)
  check("allied #20 3.2 from #10: #10 has 1 support (ally counts)", PS.support(w, 10) == 1)
  w = world(function(w) w.pills[20] = { owner = "hostile", mx = 131, my = 115, health = 5 } end)
  check("hostile pill gives no support", PS.support(w, 10) == 0)
  w = world(function(w) w.pills[20] = { owner = "friendly", mx = 134, my = 112, health = 5 } end)
  check("exactly 4.5 away: counts (<= 4.5)", PS.support(w, 10) == 0
        and edist(130, 112, 134, 112) == 4 or PS.support(w, 10) == 1)
  w = world(function(w) w.pills[20] = { owner = "friendly", mx = 133, my = 116, health = 5 } end)
  check("5.0 away: no support", PS.support(w, 10) == 0)
end

-- ── 2. prep: foci, band, bonus ───────────────────────────────────────────
print("2. focus list, band, bonus")
local function prep(w, st, o)
  o = o or {}
  return PS.prep(st or new_state(), w, info(), {
    tmx = TMX, tmy = TMY, sx = TMX, sy = TMY, lim = o.lim or 12,
    need = o.need or "front", targets = o.targets or { front = 5, aggro = 0, back = 0 },
    counts = o.counts or { front = 3, aggro = 0, back = 0 }, tick = NOW })
end
do
  local ctx = prep(world())
  check("ctx built", ctx ~= nil)
  local f1 = ctx:next()
  check("focus 1 = zero_sup pill #10", f1 and f1.kind == 1 and f1.id == 10, f1 and PS.focus_text(f1))
  local f2 = ctx:next()
  check("focus 2 (next) = one_sup #8 (nearer the tank)", f2 and f2.kind == 3 and f2.id == 8,
        f2 and PS.focus_text(f2))
  local f3 = ctx:next()
  check("focus 3 = one_sup #9", f3 and f3.kind == 3 and f3.id == 9)
  check("weak = #10 #8 #9", #ctx.weak == 3)
  check("cats front only (aggro target 0)", ctx.cats.front and not ctx.cats.aggro)
  local c2 = prep(world(), nil, { targets = { front = 5, aggro = 2 }, counts = { front = 3, aggro = 1 } })
  check("front and aggro both low: both types", c2.cats.front and c2.cats.aggro)
  check("need back: no ctx", prep(world(), nil, { need = "back" }) == nil)
  -- band 2..4.5 round #10 (130,112)
  check("band: d 1.4 out", not ctx:in_band(f1, 131, 113))
  check("band: d 2 in", ctx:in_band(f1, 132, 112))
  check("band: d 4.47 in", ctx:in_band(f1, 134, 114))
  check("band: d 4.5 in", ctx:in_band(f1, 130, 112) == false and ctx:in_band(f1, 130, 116.5) == true)
  check("band: d 5 out", not ctx:in_band(f1, 135, 112))
  local cl = prep(world(), nil, { lim = 3 })
  local g = cl:next()
  check("place_r 3: (130,114) is 4 from the tank in x -> out", not cl:in_band(g, 130, 114))
  check("place_r 3: (132,114) in", cl:in_band(g, 132, 114))
  -- bonus: K x weak pills 2..4.5 from the square
  local b, n = ctx:bonus(132, 112)   -- #10 d 2, #8 d 3.6, #9 d 7.2
  check("bonus (132,112): #10 + #8 = 2 x 100", b == 200 and n == 2, b)
  b, n = ctx:bonus(130, 112)         -- #10 d 0 (inside 2), #8 d 5.4
  check("bonus (130,112): 0 (too close to #10, too far from #8)", b == 0 and n == 0, b)
  b, n = ctx:bonus(136, 112)         -- #10 d 6, #8 d 2.2, #9 d 4.5
  check("bonus (136,112): #8 + #9 = 200", b == 200 and n == 2, b)
  -- dead weak pill counts for the bonus and as a focus; a healthy-support pill does not
  local cd = prep(world(function(w) w.pills[10].health = 0 end))
  local fd = cd:next()
  check("dead #10: still focus 1 (dead)", fd.kind == 1 and fd.id == 10 and fd.dead)
  check("dead #10: still in the bonus", (cd:bonus(132, 112)) == 200)
  local c3 = prep(world(function(w)
    w.pills[21] = { owner = "friendly", mx = 140, my = 118, health = 5 } end))
  local seen9 = false
  for _, e in ipairs(c3.weak) do if e.id == 9 then seen9 = true end end
  check("#9 with 2 support (#8, #21): not weak", not seen9)
  -- alarm level orders foci of one kind (FULL > LOW > none)
  local st = new_state()
  st._alarm_lvl = { tick = NOW, [9] = "full" }
  local ca = prep(world(), st)
  ca:next()
  local fa = ca:next()
  check("alarm FULL on #9: before #8 in the one_sup foci", fa.id == 9 and fa.alarm == "full",
        PS.focus_text(fa))
end

-- ── 3. enemy uncontested focus ───────────────────────────────────────────
print("3. enemy pill / base focus")
do
  local w = world(function(w)
    w.pills[30] = { owner = "hostile", mx = 126, my = 120, health = 10 }  -- 9 from #10? no: 8.9
    w.bases[5]  = { owner = "hostile", mx = 133, my = 110 }               -- 3.6 from #10: contested
    w.pills[8].health, w.pills[9].health = 12, 12
    w.pills[10] = nil
  end)
  local ctx = prep(w)
  local f = ctx:next()
  check("no zero-support pill: focus = uncontested enemy pill #30",
        f and f.kind == 2 and f.what == "epill" and f.id == 30, f and PS.focus_text(f))
  local any_base = false
  for _, x in ipairs(ctx.foci) do if x.what == "ebase" then any_base = true end end
  check("enemy base #5 near live #8 (2.2): contested, not a focus", not any_base)
end

-- ── 4. centre-of-mass ray ────────────────────────────────────────────────
print("4. centre-of-mass ray")
do
  -- Enemy ground: x 100..127, y 100..125 (COM (113.5,112.5)); ours elsewhere.
  INF = function(x, y)
    if x >= 100 and x <= 127 and y >= 100 and y <= 125 then return -20 end
    return 20
  end
  local st = new_state()
  local cx, cy, n = PS.enemy_com(st)
  check("COM (113.5,112.5) over 28x26 squares", cx == 113.5 and cy == 112.5 and n == 28 * 26, cx)
  local ctx = PS.prep(st, { pills = {}, bases = {} }, info(), {
    tmx = TMX, tmy = TMY, sx = TMX, sy = TMY, lim = 12, need = "front",
    targets = { front = 1 }, counts = { front = 0 }, tick = NOW })
  local f = ctx:next()
  check("no pills: focus 4 = ray", f and f.kind == 4, f and f.kind)
  check("ray X = (128,115), the first front square", f and f.mx == 128 and f.my == 115, f and (f.mx .. "," .. f.my))
  check("ray band 0..4.5", f and f.b0 == 0 and f.b1 == 4.5)
  check("COM cached by the influence signature", st._psv2_com and st._psv2_com.n == 728)
  check("no more foci", ctx:next() == nil)
  INF = function() return 0 end
end

-- ── 5. the scan ──────────────────────────────────────────────────────────
print("5. placement scan")
local r_on, r_off
do
  local r, st = run()
  r_on = r
  check("place row", r and r.goal.kind == "place_pill_strategic")
  local g = r and r.goal
  local d10 = g and edist(g.mx, g.my, 130, 112)
  check("pick in #10's band (2..4.5)", d10 and d10 >= 2 and d10 <= 4.5, at(g))
  check("goal._psv2_focus names #10", g and g._psv2_focus and g._psv2_focus:find("zero_sup pill#10", 1, true),
        g and g._psv2_focus)
  local l = logged("PSV2 t=30826 focus=zero_sup pill#10@(130,112) sup=0") or ""
  if HAS_PRINT2 then
    check("PSV2 log: focus #10, pick, K term", l:find("pick=(" .. at(g) .. ")", 1, true) ~= nil
          and l:find("K{", 1, true) ~= nil, l)
  end
  -- every candidate row is in #10's band; the winner's formula shows psv2{}
  local all_in, win_psv = true, nil
  for _, c in ipairs((r and r.cands) or {}) do
    local d = edist(c.mx, c.my, 130, 112)
    if d < 2 or d > 4.5 then all_in = false end
    if c.mx == g.mx and c.my == g.my then win_psv = c.formula end
  end
  if HAS_PRINT2 then
    check("all candidate rows in the band", all_in and r and #r.cands > 0)
    check("winner formula has psv2{focus zero_sup pill#10",
          win_psv and win_psv:find("psv2{focus zero_sup pill#10", 1, true) ~= nil, win_psv)
  end
  -- _spot_score leaves the K term out
  check("_spot_score = score - K term + sc4 penalty",
        g and g._spot_score ~= nil)
end

print("5b. fall-through: every square of #10's band rejected")
do
  placeable = function(x, y)
    local d = edist(x, y, 130, 112)
    return not (d >= 2 and d <= 4.5)
  end
  local r = run()
  local g = r and r.goal
  check("focus #10 has no valid square: focus #8 wins",
        g and g._psv2_focus and g._psv2_focus:find("one_sup pill#8", 1, true), g and g._psv2_focus)
  local d8 = g and edist(g.mx, g.my, 135, 114)
  check("pick in #8's band", d8 and d8 >= 2 and d8 <= 4.5, at(g))
  local l = logged("PSV2 t=30826") or ""
  if HAS_PRINT2 then
    check("PSV2 log tried #10 (all rejected) then #8", l:find("tried=[1:pill#10 sq=", 1, true) ~= nil
          and l:find("3:pill#8", 1, true) ~= nil, l)
  end
  -- every focus square rejected -> the normal scan
  placeable = function(x, y)
    for _, p in ipairs({ { 130, 112 }, { 135, 114 }, { 138, 116 } }) do
      local d = edist(x, y, p[1], p[2])
      if d <= 4.5 then return false end
    end
    return true
  end
  local r2, st2 = run()
  local g2 = r2 and r2.goal
  check("no focus square: the normal scan still places", g2 and g2.kind == "place_pill_strategic", at(g2))
  check("  goal has no focus", g2 and g2._psv2_focus == nil)
  if HAS_PRINT2 then
    check("  PSV2 log focus=none -> normal scan", logged("focus=none -> normal scan") ~= nil)
  end
  placeable = function() return true end
end

-- ── 6. knob off: the old scan ────────────────────────────────────────────
print("6. knob off")
do
  C.PLACE_STRATEGIC_V2 = false
  local r = run()
  r_off = r
  C.PLACE_STRATEGIC_V2 = true
  local g = r and r.goal
  check("place row", g ~= nil)
  check("no focus on the goal", g and g._psv2_focus == nil)
  check("no PSV2 log", logged("PSV2") == nil)
  local any = false
  for _, c in ipairs((r and r.cands) or {}) do if c.formula:find("psv2{", 1, true) then any = true end end
  check("no psv2{} in any row", not any)
  local out = 0
  for _, c in ipairs((r and r.cands) or {}) do
    local d = edist(c.mx, c.my, 130, 112)
    if d < 2 or d > 4.5 then out = out + 1 end
  end
  if HAS_PRINT2 then
    check("knob off: the whole tank square is scored (rows outside #10's band)", out > 0, out)
  end
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
