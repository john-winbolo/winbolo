-- =========================================================================
-- test_place_support.lua -- standalone unit tests (2026-12-05) for
-- C.PLACE_SUPPORT_TERMS (longbuild.lua LB.place_terms + the
-- eval_place_pill_strategic hook), from debug session
-- 20261205_155332_1_shakedown_chew bot1 t=17597 (spot (106,134): forest all
-- round, deep sea a fifth of its fire disc):
--   dead     -PLACE_DEAD_COVER_W x deep-sea share of the r <= 8 disc (197
--            tiles, off-map = deep sea, unknown = not sea)
--   fpocket  -PLACE_FOREST_POCKET_W x forest share of the r <= 3 disc (29)
--   1. knobs and presets
--   2. disc sizes and exact values on a synthetic terrain
--   3. row prefix sums = brute force on random terrain, any cell order
--   4. eval_place_pill_strategic: knob on adds dead + fpocket, knob off is
--      the old score; PLACE_CAND_TOP carries both terms
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_place_support.lua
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

local C  = require("constants")
local U  = require("util")
local LB = require("longbuild")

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
local function near(a, b) return math.abs(a - b) < 1e-9 end
local function K(mx, my) return my * 256 + mx end

-- ── 1. knobs ─────────────────────────────────────────────────────────────
print("1. knobs")
check("PLACE_SUPPORT_TERMS default true", C.PLACE_SUPPORT_TERMS == true, C.PLACE_SUPPORT_TERMS)
check("PRESETS.keel PLACE_SUPPORT_TERMS = false", C.PRESETS.keel.PLACE_SUPPORT_TERMS == false,
      C.PRESETS.keel.PLACE_SUPPORT_TERMS)
check("PRESETS.mast PLACE_SUPPORT_TERMS = false", C.PRESETS.mast.PLACE_SUPPORT_TERMS == false,
      C.PRESETS.mast.PLACE_SUPPORT_TERMS)
check("PLACE_DEAD_COVER_W = 60", C.PLACE_DEAD_COVER_W == 60, C.PLACE_DEAD_COVER_W)
check("PLACE_FOREST_POCKET_W = 40", C.PLACE_FOREST_POCKET_W == 40, C.PLACE_FOREST_POCKET_W)

-- ── synthetic terrain ────────────────────────────────────────────────────
-- grass everywhere; forest square 125..131 x 125..131 (covers the whole
-- r <= 3 disc round (128,128)); deep sea for x <= 121 (the r <= 8 disc round
-- (128,128) holds 8 such tiles: 7 at dx = -7, 1 at dx = -8); unknown tiles
-- at x 60..80 (not sea).
local terrain = {}
local function set_rect(x0, y0, x1, y1, tt)
  for y = y0, y1 do for x = x0, x1 do terrain[K(x, y)] = tt end end
end
set_rect(0, 100, 121, 160, C.T_DEEPSEA)
set_rect(125, 125, 131, 131, C.T_FOREST)
set_rect(60, 0, 80, 20, C.T_UNKNOWN)
local function peek(mx, my) return terrain[K(mx, my)] or C.T_GRASS end

-- brute force (the spec, tile by tile)
local function brute(cx, cy, pk)
  local nd, n8, nf, n3 = 0, 0, 0, 0
  for dy = -8, 8 do
    for dx = -8, 8 do
      if dx * dx + dy * dy <= 64 then
        n8 = n8 + 1
        local x, y = cx + dx, cy + dy
        if x < 0 or y < 0 or x > 255 or y > 255 or pk(x, y) == C.T_DEEPSEA then nd = nd + 1 end
        if dx * dx + dy * dy <= 9 then
          n3 = n3 + 1
          if x >= 0 and y >= 0 and x <= 255 and y <= 255 and pk(x, y) == C.T_FOREST then nf = nf + 1 end
        end
      end
    end
  end
  return -C.PLACE_DEAD_COVER_W * nd / n8, -C.PLACE_FOREST_POCKET_W * nf / n3, n8, n3
end

print("2. values on the synthetic terrain")
do
  check("disc sizes 197 / 29", LB.PLACE_DISC_N8 == 197 and LB.PLACE_DISC_N3 == 29,
        LB.PLACE_DISC_N8 .. "/" .. LB.PLACE_DISC_N3)
  local pc = LB.place_ctx(peek)
  local d, f, sd, sf = LB.place_terms(pc, 128, 128)
  check("(128,128) fpocket = -40 (all forest)", near(f, -40), f)
  check("(128,128) dead = -60 x 8/197", near(d, -60 * 8 / 197), d)
  check("(128,128) shares 8/197, 1", near(sd, 8 / 197) and near(sf, 1), sd .. " " .. sf)
  d, f = LB.place_terms(pc, 140, 128)
  check("(140,128) grass, no sea: 0 / 0", d == 0 and f == 0, d .. " " .. f)
  d, f = LB.place_terms(pc, 132, 128)
  -- r <= 3 disc round (132,128): forest x <= 131 -> dx <= -1: 29 - 7 (dx 0)
  -- - 5 - 5 (dx 1, 2; |dy| <= 2) - 1 (dx 3) = 11 tiles
  check("(132,128) fpocket = -40 x 11/29", near(f, -40 * 11 / 29), f)
  d, f = LB.place_terms(pc, 70, 10)
  check("unknown tiles are not sea: (70,10) dead 0", d == 0, d)
  -- corner cell: off-map tiles count as deep sea
  local bd = brute(0, 0, peek)
  d = LB.place_terms(pc, 0, 0)
  check("(0,0) off-map = deep sea, = brute force", near(d, bd) and d < -30, d)
  d = LB.place_terms(pc, 255, 255)
  check("(255,255) = brute force", near(d, (brute(255, 255, peek))), d)
  -- weights 0: term off
  local w1, w2 = C.PLACE_DEAD_COVER_W, C.PLACE_FOREST_POCKET_W
  C.PLACE_DEAD_COVER_W, C.PLACE_FOREST_POCKET_W = 0, 0
  d, f = LB.place_terms(LB.place_ctx(peek), 128, 128)
  check("weights 0: both 0", d == 0 and f == 0, d .. " " .. f)
  C.PLACE_DEAD_COVER_W, C.PLACE_FOREST_POCKET_W = w1, w2
end

print("3. row prefix sums = brute force on random terrain")
do
  math.randomseed(20261205)
  local rnd = {}
  local codes = { C.T_DEEPSEA, C.T_FOREST, C.T_GRASS, C.T_UNKNOWN, C.T_FOREST, C.T_DEEPSEA }
  local function rpeek(mx, my)
    local k = K(mx, my)
    local v = rnd[k]
    if not v then v = codes[math.random(#codes)]; rnd[k] = v end
    return v
  end
  local pc = LB.place_ctx(rpeek)
  local bad, n = 0, 0
  -- right-to-left and bottom-to-top (forces left rebuilds), then edges
  for cy = 140, 100, -3 do
    for cx = 140, 100, -2 do
      local d, f = LB.place_terms(pc, cx, cy)
      local bd, bf = brute(cx, cy, rpeek)
      n = n + 1
      if not (near(d, bd) and near(f, bf)) then bad = bad + 1 end
    end
  end
  for _, p in ipairs({ { 0, 0 }, { 3, 250 }, { 255, 0 }, { 254, 128 }, { 128, 2 }, { 1, 1 } }) do
    local d, f = LB.place_terms(pc, p[1], p[2])
    local bd, bf = brute(p[1], p[2], rpeek)
    n = n + 1
    if not (near(d, bd) and near(f, bf)) then bad = bad + 1 end
  end
  check(string.format("%d cells match brute force", n), bad == 0, bad)

  -- scan-order cost: a 41 x 41 scan (R = 20) reads each tile about once
  for y = 90, 170 do for x = 90, 170 do rpeek(x, y) end end
  pc = LB.place_ctx(rpeek)
  local t0 = os.clock()
  for cy = 108, 148 do for cx = 108, 148 do LB.place_terms(pc, cx, cy) end end
  local ms = (os.clock() - t0) * 1000
  check(string.format("R=20 scan reads %d tiles (box 57 rows x 65 cols)", pc.reads), pc.reads <= 57 * 65, pc.reads)
  print(string.format("  info R=20 scan (1681 cells) took %.2f ms", ms))
end

-- ── 4. through eval_place_pill_strategic ─────────────────────────────────
print("4. eval_place_pill_strategic")
local cpf     = require("cpathfinder")
local threat  = require("threat")
local PP      = require("pill_portfolio")
local danger  = require("danger")
local squad   = require("squad")
local builder = require("builder")
cpf.influence_at   = function() return 20 end
cpf.smart_cost_dij_only = function() return 10 end
U.is_placeable     = function() return true end
U.los_coverage     = function() return 0 end
U.ttype            = function() return 4 end
U.ttype_peek       = peek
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
C.LONG_BUILD_TERMS      = false
C.PLACE_SCAN_PILL_LINE  = false
C.STRATEGIC_PLACE_MIN_SCORE       = -1e9
C.STRATEGIC_PLACE_MIN_SCORE_FLOOR = -1e9
PP.set_targets(0, 1, 0, 0, "test")
PP.place_classify = function() return "front" end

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

local TMX, TMY = 130, 128
local function info()
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128,
           carried_pills = 2, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, shells = 40, trees = 40, mines = 0, player_number = 0 }
end
local function new_state() return { tick = 17597, perc = { enemy_tanks = {} }, _capacity = { place_r = 4 } } end
local function world()
  return { pills = { [1] = { owner = "friendly", in_tank = true, health = 0, mx = TMX, my = TMY } },
           bases = {}, pill_at = {}, base_at = {} }
end
local function ev(st, w, only)
  local ok, r = pcall(eval_pps, st, w, info(), TMX, TMY, false, 40, only)
  if not ok then print("    eval error: " .. tostring(r)); return nil end
  return r
end
local function rescore(mx, my)
  return ev(new_state(), world(), { mx = mx, my = my, sc7 = 0 })
end

do
  C.PLACE_SUPPORT_TERMS = false
  local off1, off2 = rescore(128, 128), rescore(140, 128)
  C.PLACE_SUPPORT_TERMS = true
  local on1, on2 = rescore(128, 128), rescore(140, 128)
  check("re-score works", off1 and on1 and off2 and on2, tostring(off1) .. " " .. tostring(on1))
  if off1 and on1 then
    check("(128,128): on - off = dead + fpocket = -42.44",
          near(on1 - off1, -40 - 60 * 8 / 197), on1 - off1)
    check("(140,128): on = off (no sea, no forest)", near(on2, off2), on2 - off2)
  end
  -- turtle: no terms
  C.PILL_PLACE_TURTLE = true
  local t_on = rescore(128, 128)
  C.PLACE_SUPPORT_TERMS = false
  local t_off = rescore(128, 128)
  C.PILL_PLACE_TURTLE = false
  check("turtle: no terms", t_on ~= nil and t_on == t_off, tostring(t_on) .. " " .. tostring(t_off))
end

do
  -- full scan in debug mode: PLACE_CAND_TOP rows carry dead / fpocket
  C.PLACE_SUPPORT_TERMS = true
  _G.BRAIN_DEBUG_MODE = true
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local r = ev(new_state(), world(), nil)
  _G.BRAIN_DEBUG_MODE = nil
  check("full scan picks", r ~= nil and r.goal ~= nil, r)
  local n, has = 0, false
  for _, s in ipairs(LOG) do
    if s:find("^PLACE_CAND_TOP") then
      n = n + 1
      if s:find(" dead=%-?[%d.]+ fpocket=%-?[%d.]+") then has = true end
    end
  end
  if HAS_PRINT2 then
    check("PLACE_CAND_TOP: 5 rows with dead / fpocket", n == 5 and has, n)
  end
  if n > 0 then for _, s in ipairs(LOG) do if s:find("^PLACE_CAND_TOP") then print("    " .. s:sub(1, 200)); break end end end
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
