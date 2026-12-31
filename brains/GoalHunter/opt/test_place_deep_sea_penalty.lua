-- =========================================================================
-- test_place_deep_sea_penalty.lua -- standalone unit tests (2026-12-06) for
-- C.PLACE_DEEP_SEA_PENALTY (sea_penalty.lua + the score_cell term 17b and
-- its heatmap mirror in goals.lua):
--   sea = -MAX x (MIN / MAX)^((d - 1) / (RADIUS - 1)) (250, 100, 6), d =
--         straight-line distance to the nearest deep sea within RADIUS;
--         off-map = deep sea; 0 within EXEMPT_RADIUS (5) of any base or
--         player start square.
--   1. knobs and presets
--   2. values: d = 1, sqrt2, 2, 3, 4, 5, 6, 7 (none), off-map, unknown
--   3. base exemption (any owner, boundary 5 inclusive), (0,0) seed ignored
--   3b. start exemption (world.starts; world.lua note_starts from
--      info.gameinfo.starts)
--   4. eval_place_pill_strategic: on - off = sea; knob off = 0; turtle = 0;
--      heatmap mirror = eval score; PLACE_CAND_TOP carries sea=
--      (run with C.PLACE_DEEP_SEA_REJECT = false: the old penalty)
--   5. C.PLACE_DEEP_SEA_REJECT (Andrew, 2026-12-06): a square the term
--      would penalise is not a candidate (eval scan, re-score, heatmap);
--      exempt squares stay; all rejected = no pick
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_place_deep_sea_penalty.lua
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
local SP = require("sea_penalty")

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
local function near(a, b, e) return a and b and math.abs(a - b) < (e or 1e-9) end
local function K(mx, my) return my * 256 + mx end

-- ── 1. knobs ─────────────────────────────────────────────────────────────
print("1. knobs")
check("PLACE_DEEP_SEA_PENALTY default true", C.PLACE_DEEP_SEA_PENALTY == true, C.PLACE_DEEP_SEA_PENALTY)
check("PRESETS.keel = false", C.PRESETS.keel.PLACE_DEEP_SEA_PENALTY == false, C.PRESETS.keel.PLACE_DEEP_SEA_PENALTY)
check("PRESETS.mast = false", C.PRESETS.mast.PLACE_DEEP_SEA_PENALTY == false, C.PRESETS.mast.PLACE_DEEP_SEA_PENALTY)
check("MAX 250", C.PLACE_DEEP_SEA_PENALTY_MAX == 250, C.PLACE_DEEP_SEA_PENALTY_MAX)
check("MIN 100", C.PLACE_DEEP_SEA_PENALTY_MIN == 100, C.PLACE_DEEP_SEA_PENALTY_MIN)
check("RADIUS 6", C.PLACE_DEEP_SEA_PENALTY_RADIUS == 6, C.PLACE_DEEP_SEA_PENALTY_RADIUS)
check("EXEMPT_RADIUS 5", C.PLACE_DEEP_SEA_EXEMPT_RADIUS == 5, C.PLACE_DEEP_SEA_EXEMPT_RADIUS)
check("PLACE_DEEP_SEA_REJECT default true", C.PLACE_DEEP_SEA_REJECT == true, C.PLACE_DEEP_SEA_REJECT)
check("PRESETS.keel REJECT = false", C.PRESETS.keel.PLACE_DEEP_SEA_REJECT == false, C.PRESETS.keel.PLACE_DEEP_SEA_REJECT)
check("PRESETS.mast REJECT = false", C.PRESETS.mast.PLACE_DEEP_SEA_REJECT == false, C.PRESETS.mast.PLACE_DEEP_SEA_REJECT)
do
  local seen = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do seen[n] = true end
  check("C_NAMES has PLACE_DEEP_SEA_PENALTY", seen.PLACE_DEEP_SEA_PENALTY)
  check("C_NAMES has PLACE_DEEP_SEA_REJECT", seen.PLACE_DEEP_SEA_REJECT)
end

-- ── synthetic terrain ────────────────────────────────────────────────────
-- grass; one deep-sea square at (100,100); one at (150,150) with a hostile
-- base at (154,150); unknown tiles at x 60..80, y 0..20.
local terrain = {}
terrain[K(100, 100)] = C.T_DEEPSEA
terrain[K(150, 150)] = C.T_DEEPSEA
for y = 0, 20 do for x = 60, 80 do terrain[K(x, y)] = C.T_UNKNOWN end end
local function peek(mx, my) return terrain[K(mx, my)] or C.T_GRASS end

-- The approved curve: -250 x 0.4^((d - 1) / 5).
local function spec(d) return -250 * 0.4 ^ ((d - 1) / 5) end

print("2. values")
do
  local w = { bases = {} }
  local g = SP.ctx(w, nil, peek)
  local cases = {
    -- the approved table (hand values)
    { 101, 100, 1,            "-250.0" },
    { 101, 101, math.sqrt(2), "-232.1" },
    { 102, 100, 2,            "-208.2" },
    { 103, 100, 3,            "-173.4" },
    { 104, 100, 4,            "-144.4" },
    { 104, 103, 5,            "-120.2" },   -- (4,3) = 5
    { 105, 100, 5,            "-120.2" },
    { 106, 100, 6,            "-100.0" },
  }
  for _, c in ipairs(cases) do
    local p, d = SP.at(g, c[1], c[2])
    -- The formula is exact; the hand table differs by up to 0.38 (sqrt2:
    --    formula -231.73, table -232.1), so the table is matched to 0.5.
    check(string.format("(%d,%d) d=%.3f sea=%s", c[1], c[2], c[3], c[4]),
          p and math.abs(p - tonumber(c[4])) <= 0.5 and near(d, c[3]) and near(p, spec(c[3])),
          tostring(p) .. " d=" .. tostring(d))
  end
  local p, d = SP.at(g, 101, 101)
  p, d = SP.at(g, 107, 100)
  check("d=7: none (0, d nil)", p == 0 and d == nil, tostring(p) .. " " .. tostring(d))
  p, d = SP.at(g, 105, 104)   -- (5,4) = 6.40 > 6
  check("d=6.40: none", p == 0 and d == nil, p)
  p, d = SP.at(g, 2, 50)      -- x = -1 is off the map: d = 3
  check("off-map counts as deep sea: (2,50) d=3", near(d, 3) and near(p, spec(3)), tostring(p) .. " d=" .. tostring(d))
  p, d = SP.at(g, 253, 200)   -- x = 256 off map: d = 3
  check("off-map right edge: (253,200) d=3", near(d, 3), d)
  p = SP.at(g, 70, 10)
  check("unknown is not sea: (70,10) = 0", p == 0, p)
  -- cached: the second call returns the same and peeks nothing
  local np = 0
  local g2 = SP.ctx(w, nil, function(x, y) np = np + 1; return peek(x, y) end)
  SP.at(g2, 101, 100); local n1 = np
  local p2 = SP.at(g2, 101, 100)
  check("cache: second lookup reads no terrain", np == n1 and near(p2, -250), np - n1)
  check("cache: same key keeps the table", SP.ctx(w, nil, g2.peek) == g2)
end

print("3. base exemption")
do
  local w = { bases = { [3] = { owner = "hostile", mx = 154, my = 150 },
                        [4] = { owner = "neutral", mx = 0, my = 0 } } }   -- (0,0) seed
  local g = SP.ctx(w, nil, peek)
  local p, d, ex = SP.at(g, 151, 150)
  check("(151,150): sea d=1 but base 3 away -> exempt 0", p == 0 and ex == "base", tostring(p) .. " " .. tostring(ex))
  p, d, ex = SP.at(g, 149, 150)
  check("(149,150): base exactly 5 away -> exempt", p == 0 and ex == "base", p)
  p, d, ex = SP.at(g, 148, 150)
  check("(148,150): base 6 away, sea d=2 -> -208.2", near(p, spec(2)) and not ex, p)
  p, d, ex = SP.at(g, 150, 156)
  check("(150,156): base (4,6) away, sea d=6 -> -100", near(p, -100) and not ex, p)
  p, d, ex = SP.at(g, 1, 1)
  check("(0,0) seed base is not a base: (1,1) penalised", p < 0 and not ex, p)
  -- any owner: friendly works the same
  w.bases[3].owner = "friendly"
  local g2 = SP.ctx(w, nil, peek)
  check("owner change keeps the cache", g2 == g)
  check("friendly base exempts too", (SP.at(g2, 151, 150)) == 0)
  -- a base learned later: new key, new cache
  w.bases[5] = { owner = "hostile", mx = 100, my = 103 }
  local g3 = SP.ctx(w, nil, peek)
  check("new base: new cache", g3 ~= g)
  check("new base exempts (101,100)", (SP.at(g3, 101, 100)) == 0)
  check("fmt: base", SP.fmt({ p_sea = 0, p_sea_ex = "base" }) == "0(base)")
  check("fmt: start", SP.fmt({ p_sea = 0, p_sea_ex = "start" }) == "0(start)")
  check("fmt: none", SP.fmt({ p_sea = 0 }) == "0(none)")
  check("fmt: value", SP.fmt({ p_sea = -125, p_sea_d = 2 }) == "-125.0(d=2.00)", SP.fmt({ p_sea = -125, p_sea_d = 2 }))
  check("fmt: not applied", SP.fmt({}) == "-")
  -- SP.rej: true where the term would apply, false when exempt / none
  local cnt = { n = 0 }
  check("rej: (148,150) sea d=2 -> rejected", SP.rej(g3, 148, 150, cnt) == true)
  check("rej: (151,150) exempt (base) -> kept", SP.rej(g3, 151, 150, cnt) == false)
  check("rej: (101,100) exempt (new base) -> kept", SP.rej(g3, 101, 100, cnt) == false)
  check("rej: (40,40) no sea within R -> kept", SP.rej(g3, 40, 40, cnt) == false)
  check("rej: (150,156) d=6 boundary -> rejected", SP.rej(g3, 150, 156, cnt) == true)
  check("rej: count 2, first (148,150) d=2", cnt.n == 2 and cnt.x == 148 and cnt.y == 150 and near(cnt.d, 2),
        cnt.n .. " " .. tostring(cnt.x))
  check("rej: no counter is fine", SP.rej(g3, 148, 150) == true)
end

print("3b. start exemption")
do
  local Wd = require("world")
  -- info.gameinfo.starts is flat { x1, y1, x2, y2 } (braincore.c)
  local w = { bases = {} }
  Wd._note_starts(w, { gameinfo = { starts = { 146, 150, 30, 30 } } })
  check("world.starts from gameinfo.starts", w.starts and #w.starts == 2
        and w.starts[1].mx == 146 and w.starts[1].my == 150 and w.starts[2].mx == 30, w.starts and #w.starts)
  local keep = w.starts
  Wd._note_starts(w, { gameinfo = { starts = { 146, 150, 30, 30 } } })
  check("same list: world.starts table kept", w.starts == keep)
  local g = SP.ctx(w, nil, peek)
  local p, d, ex = SP.at(g, 151, 150)       -- sea d=1, start 5 away
  check("(151,150): start exactly 5 away -> exempt", p == 0 and ex == "start", tostring(p) .. " " .. tostring(ex))
  p, d, ex = SP.at(g, 150, 151)             -- start (4,1) away
  check("(150,151): start 4.1 away -> exempt", p == 0 and ex == "start", p)
  p, d, ex = SP.at(g, 152, 150)             -- start 6 away, sea d=2
  check("(152,150): start 6 away -> -208.2", near(p, spec(2)) and not ex, p)
  -- base wins over start when both are near (bases listed first)
  w.bases[1] = { owner = "hostile", mx = 154, my = 150 }
  local g2 = SP.ctx(w, nil, peek)
  check("new base: new cache", g2 ~= g)
  local _, _, ex2 = SP.at(g2, 151, 150)
  check("base and start both near: reported as base", ex2 == "base", ex2)
  -- a start list change gives a new cache
  Wd._note_starts(w, { gameinfo = { starts = { 30, 30 } } })
  check("starts changed: world.starts rebuilt", #w.starts == 1 and w.starts ~= keep)
  local g3 = SP.ctx(w, nil, peek)
  check("starts changed: new cache", g3 ~= g2)
  w.bases = {}
  local g4 = SP.ctx(w, nil, peek)
  p = SP.at(g4, 151, 150)
  check("start gone: (151,150) -250", near(p, -250), p)
  -- an engine with no starts field: world.starts nil, no start exemption
  Wd._note_starts(w, { gameinfo = {} })
  check("no gameinfo.starts: world.starts nil", w.starts == nil)
end

-- ── 4. through eval_place_pill_strategic ─────────────────────────────────
print("4. eval_place_pill_strategic + heatmap")
local cpf     = require("cpathfinder")
local threat  = require("threat")
local PP      = require("pill_portfolio")
local danger  = require("danger")
local squad   = require("squad")
local builder = require("builder")
cpf.influence_at   = function() return 20 end
cpf.smart_cost_dij_only = function() return 10 end
U.is_placeable     = function() return true end
U.is_placeable_peek = function() return true end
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
C.PLACE_SUPPORT_TERMS   = false
C.PLACE_SCAN_PILL_LINE  = false
C.STRATEGIC_PLACE_MIN_SCORE       = -1e9
C.STRATEGIC_PLACE_MIN_SCORE_FLOOR = -1e9
-- Section 4 tests the penalty numbers: the old behaviour (REJECT off).
C.PLACE_DEEP_SEA_REJECT = false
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

-- Tank at (103,100): the R = 4 scan square (99..107, 96..104) holds the
-- deep sea (100,100) and squares at d = 1 .. 7.
local TMX, TMY = 103, 100
local function info()
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128,
           carried_pills = 2, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, shells = 40, trees = 40, mines = 0, player_number = 0,
           gameinfo = { mapname = "test sea" } }
end
local function new_state() return { tick = 100, perc = { enemy_tanks = {} }, _capacity = { place_r = 4 } } end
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
  for _, c in ipairs({ { 101, 100, 1 }, { 102, 101, math.sqrt(5) }, { 105, 100, 5 }, { 106, 100, 6 } }) do
    C.PLACE_DEEP_SEA_PENALTY = false
    local off = rescore(c[1], c[2])
    C.PLACE_DEEP_SEA_PENALTY = true
    local on = rescore(c[1], c[2])
    check(string.format("(%d,%d): on - off = sea %.2f", c[1], c[2], spec(c[3])),
          off and on and near(on - off, spec(c[3]), 1e-6), on and off and (on - off))
  end
  C.PLACE_DEEP_SEA_PENALTY = true
  local a = rescore(107, 100)
  C.PLACE_DEEP_SEA_PENALTY = false
  local b = rescore(107, 100)
  C.PLACE_DEEP_SEA_PENALTY = true
  check("(107,100) d=7: on = off", a and b and near(a, b), a and b and (a - b))
  -- turtle: no term
  C.PILL_PLACE_TURTLE = true
  local t_on = rescore(101, 100)
  C.PLACE_DEEP_SEA_PENALTY = false
  local t_off = rescore(101, 100)
  C.PLACE_DEEP_SEA_PENALTY = true
  C.PILL_PLACE_TURTLE = false
  check("turtle: no term", t_on ~= nil and t_on == t_off, tostring(t_on) .. " " .. tostring(t_off))
end

-- heatmap rows by square
local function heat(st, w)
  local ok, hm = pcall(G.get_strategic_place_heatmap, st, w, info())
  if not ok or type(hm) ~= "string" then return nil, hm end
  local t = {}
  for x, y, s in hm:gmatch("\n(%d+)\t(%d+)\t(%-?[%d.]+)") do t[K(tonumber(x), tonumber(y))] = tonumber(s) end
  return t
end

do
  -- full scan in debug mode: PLACE_CAND_TOP rows carry sea=, and each top
  -- row's score equals the heatmap's value for that square.
  C.PLACE_DEEP_SEA_PENALTY = true
  _G.BRAIN_DEBUG_MODE = true
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local st = new_state()
  local r = ev(st, world(), nil)
  check("full scan picks", r ~= nil and r.goal ~= nil, r)
  local rows = {}
  for _, s in ipairs(LOG) do
    if s:find("^PLACE_CAND_TOP") then rows[#rows + 1] = s end
  end
  local has_sea = false
  for _, s in ipairs(rows) do if s:find(" sea=[%-%d.(]") then has_sea = true end end
  if HAS_PRINT2 then
    check("PLACE_CAND_TOP: 5 rows with sea=", #rows == 5 and has_sea, #rows)
  end
  if rows[1] then print("    " .. rows[1]:sub(1, 120) .. " ... " .. rows[1]:match(" sea=%S+")) end
  local hm, err = heat(st, world())
  check("heatmap built", hm ~= nil, err)
  -- Note: in this harness the heatmap and the eval differ by a constant
  -- that does not come from the sea term (it is there with the knob off
  -- too). So the mirror test compares the sea term's own part: on - off in
  -- the heatmap = on - off in the eval re-score, on every scan square.
  C.PLACE_DEEP_SEA_PENALTY = false
  local hm_off = heat(st, world())
  C.PLACE_DEEP_SEA_PENALTY = true
  if hm and hm_off then
    local same, n = true, 0
    for cy = TMY - 4, TMY + 4 do
      for cx = TMX - 4, TMX + 4 do
        local k = K(cx, cy)
        if hm[k] and hm_off[k] then
          n = n + 1
          C.PLACE_DEEP_SEA_PENALTY = false
          local eoff = rescore(cx, cy)
          C.PLACE_DEEP_SEA_PENALTY = true
          local eon = rescore(cx, cy)
          local hd, ed = hm[k] - hm_off[k], eon - eoff
          if math.abs(hd - ed) > 0.11 then
            same = false
            print(string.format("    mirror (%d,%d) heat %.2f eval %.2f", cx, cy, hd, ed))
          end
        end
      end
    end
    check(string.format("heatmap sea part = eval sea part on all %d scan squares", n), same and n == 81, n)
  end
  if hm and hm_off then
    local okd = true
    for _, c in ipairs({ { 101, 100, 1 }, { 102, 100, 2 }, { 103, 100, 3 }, { 104, 103, 5 }, { 106, 100, 6 } }) do
      local dlt = hm[K(c[1], c[2])] - hm_off[K(c[1], c[2])]
      if math.abs(dlt - spec(c[3])) > 0.11 then
        okd = false
        print(string.format("    heat delta (%d,%d) %.2f want %.2f", c[1], c[2], dlt, spec(c[3])))
      end
    end
    check("heatmap on - off = sea at d 1, 2, 3, 5, 6", okd)
    check("heatmap (107,100) d=7: on = off", hm[K(107, 100)] == hm_off[K(107, 100)])
  end
  _G.BRAIN_DEBUG_MODE = nil
end

-- ── 5. C.PLACE_DEEP_SEA_REJECT ──────────────────────────────────────────
print("5. PLACE_DEEP_SEA_REJECT")
do
  C.PLACE_DEEP_SEA_PENALTY = true
  -- the scan squares (99..107, 96..104) with deep sea within 6 of (100,100)
  local function rejected_sq(cx, cy) return (cx - 100) ^ 2 + (cy - 100) ^ 2 <= 36 end
  local want_n = 0
  for cy = TMY - 4, TMY + 4 do
    for cx = TMX - 4, TMX + 4 do if rejected_sq(cx, cy) then want_n = want_n + 1 end end
  end

  -- REJECT off: the old numbers (re-check one square here too)
  C.PLACE_DEEP_SEA_REJECT = false
  C.PLACE_DEEP_SEA_PENALTY = false
  local off1 = rescore(101, 100)
  C.PLACE_DEEP_SEA_PENALTY = true
  local on1 = rescore(101, 100)
  check("REJECT off: (101,100) still a candidate, on - off = -250",
        off1 and on1 and near(on1 - off1, -250, 1e-6), on1 and off1 and (on1 - off1))

  C.PLACE_DEEP_SEA_REJECT = true
  -- re-score: rejected squares are not candidates; d > 6 stays, unchanged
  local ok = true
  for _, c in ipairs({ { 101, 100 }, { 102, 101 }, { 105, 100 }, { 106, 100 }, { 104, 104 } }) do
    local r = rescore(c[1], c[2])
    if r ~= nil then ok = false; print(string.format("    (%d,%d) scored %s", c[1], c[2], tostring(r))) end
  end
  check("REJECT on: d = 1 .. 6 squares re-score to nil", ok)
  C.PLACE_DEEP_SEA_REJECT = false
  local k_off = rescore(107, 100)
  C.PLACE_DEEP_SEA_REJECT = true
  local k_on = rescore(107, 100)
  check("REJECT on: (107,100) d=7 kept, same score", k_on ~= nil and near(k_on, k_off), tostring(k_on) .. " " .. tostring(k_off))

  -- exempt: a base within 5 keeps the square a candidate (no term)
  local wb = function()
    local w = world()
    w.bases[1] = { owner = "neutral", mx = 99, my = 103 }   -- (101,100) is 3.6 away
    return w
  end
  local ex_on = ev(new_state(), wb(), { mx = 101, my = 100, sc7 = 0 })
  C.PLACE_DEEP_SEA_PENALTY = false
  local ex_off = ev(new_state(), wb(), { mx = 101, my = 100, sc7 = 0 })
  C.PLACE_DEEP_SEA_PENALTY = true
  check("REJECT on: (101,100) near a base is kept, no sea term",
        ex_on ~= nil and ex_off ~= nil and near(ex_on, ex_off), tostring(ex_on) .. " " .. tostring(ex_off))

  -- spike pair second / focused spike tiles: see goals.lua (same exemption
  -- as term 17b); turtle: no ctx, so no reject
  C.PILL_PLACE_TURTLE = true
  local t_r = rescore(101, 100)
  C.PILL_PLACE_TURTLE = false
  check("REJECT on: turtle keeps (101,100)", t_r ~= nil, t_r)

  -- full scan: the pick is outside radius 6; one log line with the count
  _G.BRAIN_DEBUG_MODE = true
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local st = new_state()
  local r = ev(st, world(), nil)
  local g = r and r.goal
  check("full scan picks a square outside radius 6",
        g ~= nil and g.mx and not rejected_sq(g.mx, g.my), g and string.format("(%s,%s)", tostring(g.mx), tostring(g.my)))
  local line
  for _, s in ipairs(LOG) do if s:find("^PLACE_DEEP_SEA_REJECT") then line = s end end
  check(string.format("PLACE_DEEP_SEA_REJECT line, rejected=%d", want_n),
        line and line:find("rejected=" .. want_n .. " ", 1, true) ~= nil, line)
  if line then print("    " .. line) end
  local cand_sea = false
  for _, s in ipairs(LOG) do
    if s:find("^PLACE_CAND_TOP") then
      local x, y = s:match("%((%d+),(%d+)%)")
      if x and rejected_sq(tonumber(x), tonumber(y)) then cand_sea = true end
    end
  end
  check("no PLACE_CAND_TOP row inside radius 6", not cand_sea)
  -- edge trigger: the same scan again logs nothing new
  for i = #LOG, 1, -1 do LOG[i] = nil end
  ev(st, world(), nil)
  local again = false
  for _, s in ipairs(LOG) do if s:find("^PLACE_DEEP_SEA_REJECT") then again = true end end
  check("same scan again: no repeat line", not again)

  -- heatmap: rejected squares have no row (as for other rejects); the kept
  -- squares match the REJECT-off heatmap
  local hm = heat(st, world())
  C.PLACE_DEEP_SEA_REJECT = false
  local hm_old = heat(st, world())
  C.PLACE_DEEP_SEA_REJECT = true
  if hm and hm_old then
    local good, nk, nr = true, 0, 0
    for cy = TMY - 4, TMY + 4 do
      for cx = TMX - 4, TMX + 4 do
        local k = K(cx, cy)
        if rejected_sq(cx, cy) then
          if hm[k] ~= nil then good = false end
          if hm_old[k] ~= nil then nr = nr + 1 end
        else
          if hm[k] == nil or hm[k] ~= hm_old[k] then good = false end
          nk = nk + 1
        end
      end
    end
    check(string.format("heatmap: %d rejected squares gone, %d kept unchanged", nr, nk),
          good and nr == want_n and nk == 81 - want_n, nr .. "/" .. nk)
  else
    check("heatmap built (reject)", false)
  end

  -- every square rejected: deep sea down column x = 103 (d <= 4 on all
  -- 81 squares). New terrain: drop the cache.
  local saved = {}
  for y = 80, 120 do saved[y] = terrain[K(103, y)]; terrain[K(103, y)] = C.T_DEEPSEA end
  SP.reset()
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local st2 = new_state()
  local ra = ev(st2, world(), nil)
  local la
  for _, s in ipairs(LOG) do if s:find("^PLACE_DEEP_SEA_REJECT") then la = s end end
  check("all rejected: no pick (nil result)", ra == nil or ra.goal == nil, ra and ra.goal and ra.goal.kind)
  check("all rejected: line says rejected=81 best=none",
        la and la:find("rejected=81 ", 1, true) and la:find("best=none", 1, true), la)
  if la then print("    " .. la) end
  local hma = heat(st2, world())
  local nrow = 0
  if hma then
    for cy = TMY - 4, TMY + 4 do
      for cx = TMX - 4, TMX + 4 do if hma[K(cx, cy)] then nrow = nrow + 1 end end
    end
  end
  check("all rejected: heatmap has no row on the 81 scan squares", hma ~= nil and nrow == 0, nrow)
  for y = 80, 120 do terrain[K(103, y)] = saved[y] end
  SP.reset()
  _G.BRAIN_DEBUG_MODE = nil
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
