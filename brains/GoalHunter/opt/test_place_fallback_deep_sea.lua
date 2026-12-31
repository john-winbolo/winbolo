-- =========================================================================
-- test_place_fallback_deep_sea.lua -- standalone unit tests (2026-12-10)
-- for the C.PLACE_DEEP_SEA_REJECT gap in C.PLACE_FRONT_FALLBACK (bug fix,
-- debug session 20261209_235434_1_helm100c_g016 bot1 t=6247: the fallback
-- picked (145,124) with deep sea 1 tile off, nearest base 8.2 tiles):
--   1. knobs: REJECT on by default, off in PRESETS.mast
--   2. eval: the step 1 fallback tile has no deep sea within RADIUS; the
--      PLACE_DEEP_SEA_REJECT site=front_fallback line and deep_sea=N
--   3. knob off (the mast value): the old pick, beside the sea
--   4. base exemption: a base within EXEMPT_RADIUS keeps the old pick
--   5. the cached pick's re-check (still_ok) drops a rejected tile
-- No engine: influence is a stub (x < 150 enemy -30, x >= 150 ours +20), so
-- the front line is the x = 149 / 150 columns. Deep sea: a blob at
-- x 152..153, y 126..130 (the old pick (150,128) is 2 tiles from it).
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_place_fallback_deep_sea.lua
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
local U       = require("util")
local cpf     = require("cpathfinder")
local threat  = require("threat")
local PP      = require("pill_portfolio")
local danger  = require("danger")
local squad   = require("squad")
local builder = require("builder")
local G       = require("goals")
local SP      = require("sea_penalty")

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

-- ── Engine stand-ins (as test_place_front_fallback.lua) ──────────────────
local function blob(x, y) return x >= 152 and x <= 153 and y >= 126 and y <= 130 end
local SEA_ON = true
cpf.influence_at   = function(x, y) return (x < 150) and -30 or 20 end
cpf.smart_cost_dij_only = function() return 10 end
U.is_placeable     = function(x, y) return not (SEA_ON and blob(x, y)) end
U.los_coverage     = function() return 0 end
U.ttype            = function() return 4 end
U.ttype_peek       = function(x, y) return (SEA_ON and blob(x, y)) and C.T_DEEPSEA or 4 end
threat.at          = function() return 0 end
threat.coverage_at = function() return 0 end
threat.pill_at     = function() return 0 end
danger.should_panic_build = function() return false, 0, "test" end
squad.blitz_shot_lines = function() return nil end
builder.place_tile_valid = function() return true end
builder.guard_build_spot = function() return 160, 131, 1 end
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
C.PLACE_FALLBACK_SPACING = false
PP.set_targets(0, 0, 1, 0, "test")
-- No usable scan spot: the fallback runs.
C.STRATEGIC_PLACE_MIN_SCORE       = 1e9
C.STRATEGIC_PLACE_MIN_SCORE_FLOOR = 1e9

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
local function info()
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128,
           carried_pills = 3, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, shells = 40, trees = 40, mines = 0, player_number = 0,
           gameinfo = { mapname = "test_sea" } }
end
local function world(bases)
  return { pills = {}, bases = bases or {}, pill_at = {}, base_at = {} }
end
local function logged(pat)
  for _, s in ipairs(LOG) do if s:find(pat) then return s end end
  return nil
end
-- 10 s of no usable spot (one eval every 50 ticks), then the step 1 row.
local function fallback(w)
  LOG = {}
  SP.reset()
  local st = { tick = 29950, perc = { enemy_tanks = {} } }
  local r
  while st.tick < 30500 do
    st.tick = st.tick + 50
    local ok, res = pcall(eval_pps, st, w, info(), TMX, TMY, false, 40, nil)
    if not ok then print("    eval error: " .. tostring(res)) end
    r = ok and res or nil
  end
  return r, st
end
local function sea_d(mx, my)
  SP.reset()
  local _, d = SP.at(SP.ctx(world(), info()), mx, my)
  return d
end

-- ── 1. knobs ─────────────────────────────────────────────────────────────
print("1. knobs")
check("PLACE_DEEP_SEA_REJECT default true", C.PLACE_DEEP_SEA_REJECT == true)
check("PLACE_DEEP_SEA_PENALTY default true", C.PLACE_DEEP_SEA_PENALTY == true)
check("PRESETS.mast PLACE_DEEP_SEA_REJECT = false", C.PRESETS.mast.PLACE_DEEP_SEA_REJECT == false)
check("PLACE_FRONT_FALLBACK default true", C.PLACE_FRONT_FALLBACK == true)

-- ── 2. knob on: the fallback tile is clear of deep sea ───────────────────
print("2. knob on")
do
  local r = fallback(world())
  local g = r and r.goal
  check("fallback row", g ~= nil and g._place_fallback == 2, g and g._place_fallback)
  check("  not the old pick (150,128) beside the sea", g and not (g.mx == 150 and g.my == 128),
        g and (g.mx .. "," .. g.my))
  check("  no deep sea within RADIUS of the pick", g and sea_d(g.mx, g.my) == nil,
        g and tostring(sea_d(g.mx, g.my)))
  check("  pick (150,120): nearest clear front tile, lower row on a tie",
        g and g.mx == 150 and g.my == 120, g and (g.mx .. "," .. g.my))
  local s = logged("^PLACE_DEEP_SEA_REJECT t=%d+ site=front_fallback rejected=%d+ first=")
  check("  PLACE_DEEP_SEA_REJECT site=front_fallback line", s ~= nil, LOG[#LOG])
  check("  the line names the pick", s and s:find("%-> best=%(150,120%)") ~= nil, s)
  s = logged("^PLACE_FALLBACK t=30500 step=1 band=2 .* deep_sea=%d+")
  if HAS_PRINT2 then
    check("  PLACE_FALLBACK reason has deep_sea=N", s ~= nil, logged("^PLACE_FALLBACK t="))
  end
end

-- ── 3. knob off (mast): the old pick ─────────────────────────────────────
print("3. knob off")
do
  C.PLACE_DEEP_SEA_REJECT = false
  local r = fallback(world())
  local g = r and r.goal
  check("knob off: old pick (150,128)", g and g.mx == 150 and g.my == 128, g and (g.mx .. "," .. g.my))
  check("  no front_fallback reject line", logged("site=front_fallback") == nil)
  check("  no deep_sea= on the reason", logged("deep_sea=") == nil, logged("deep_sea="))
  C.PLACE_DEEP_SEA_REJECT = true
end

-- ── 4. base exemption ────────────────────────────────────────────────────
print("4. base exemption")
do
  -- A base at (150,132): (150,128) is 4 tiles off, within EXEMPT_RADIUS 5.
  local r = fallback(world({ [1] = { mx = 150, my = 132, owner = "neutral" } }))
  local g = r and r.goal
  check("base within 5: old pick (150,128) kept", g and g.mx == 150 and g.my == 128,
        g and (g.mx .. "," .. g.my))
end

-- ── 5. the cached pick's re-check ────────────────────────────────────────
print("5. still_ok")
do
  local PF = require("place_fallback")
  local NOEX = function() return false end
  local st = { tick = 30500, perc = { enemy_tanks = {} }, _pff = { carry = 3 } }
  local w = world()
  -- First pick with an all-land sea context: (150,128).
  SP.reset()
  local land = SP.ctx(w, info(), function() return 4 end)
  local mx, my = PF.pick_cached(st, w, info(), TMX, TMY, TMX, TMY, 12, 2, NOEX, nil, false, land)
  check("land context: pick (150,128)", mx == 150 and my == 128, tostring(mx) .. "," .. tostring(my))
  -- Same cache key, now the sea context: the re-check drops (150,128).
  SP.reset()
  local sea = SP.ctx(w, info())
  st.tick = st.tick + 1
  mx, my = PF.pick_cached(st, w, info(), TMX, TMY, TMX, TMY, 12, 2, NOEX, nil, false, sea)
  check("sea context in the cache window: re-check fails, new pick (150,120)",
        mx == 150 and my == 120, tostring(mx) .. "," .. tostring(my))
  -- dsp nil: the cached tile stands (the old re-check).
  mx, my = PF.pick_cached(st, w, info(), TMX, TMY, TMX, TMY, 12, 2, NOEX, nil, false, nil)
  check("dsp nil: cached tile (150,120) stands", mx == 150 and my == 120, tostring(mx) .. "," .. tostring(my))
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
