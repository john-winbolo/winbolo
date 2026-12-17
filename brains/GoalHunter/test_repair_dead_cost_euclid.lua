-- =========================================================================
-- test_repair_dead_cost_euclid.lua — standalone unit tests (2026-12-08) for
-- C.REPAIR_DEAD_COST_EUCLID (goals.lua compute_repair_dead_cost).
-- Andrew's Dec 8 2026 report: the repair cost of a dead pill was "overly
-- expensive". watch_oil 20261208_222708 bot1 t=13429: pill (126,140), tank
-- (143,115), a 17 x 25 diagonal. Manhattan says 42 tiles; past the 14-tile
-- knee every 2 tiles doubles the cost, so the dist term was 491,622. The
-- straight line is 30.2 tiles.
--   1. knob on: tiles = 30.2 (straight line), dist and terrain terms from it;
--   2. knob off: tiles = 42 (Manhattan), dist term 491,622, the old cost;
--   3. a straight (non-diagonal) trip costs the same either way;
--   4. the print2 line names the tile count and the measure;
--   5. knobs: default true, KEEL and MAST false, pool_render C_NAMES.
-- No engine: the LGM walk sim is a stub that returns a fixed tick count.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_repair_dead_cost_euclid.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.cpf_dijkstra_lookup_by_kind = function() return 100 end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.get_terrain = function() return 7 end  -- grass everywhere

-- The LGM walk sim: a fixed tick count (WALK) for every trip.
local WALK = 500
_G.cpf_lgm_travel_ticks_map = function() return WALK end

-- Capture the print2 lines (callable; every method is a no-op).
local lines = {}
package.loaded["print2"] = setmetatable({}, {
  __call = function(_, msg) lines[#lines + 1] = msg end,
  __index = function() return function() end end,
})

local C = require("constants")
local G = require("goals")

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
local function near(a, b, eps) return type(a) == "number" and math.abs(a - b) <= (eps or 0.01) end

-- The cost by hand, from the constants (base + dist + terrain; no snipe).
local function by_hand(tiles)
  local sweet, knee = C.REPAIR_DEAD_SWEET_TILES, C.REPAIR_DEAD_KNEE_TILES
  local dist
  if tiles <= sweet then
    dist = tiles * C.REPAIR_DEAD_NEAR_W
  elseif tiles <= knee then
    dist = sweet * C.REPAIR_DEAD_NEAR_W + (tiles - sweet) * C.REPAIR_DEAD_MID_W
  else
    local kv = sweet * C.REPAIR_DEAD_NEAR_W + (knee - sweet) * C.REPAIR_DEAD_MID_W
    dist = kv + C.REPAIR_DEAD_EXP_SCALE
                * (C.REPAIR_DEAD_EXP_BASE ^ ((tiles - knee) / C.REPAIR_DEAD_EXP_STEP_TILES) - 1)
  end
  local terr = math.max(0, WALK - tiles * C.REPAIR_DEAD_GRASS_TICKS_PER_TILE)
               * C.REPAIR_DEAD_TERRAIN_W
  return C.REPAIR_DEAD_BASE_COST + dist + terr, dist, terr
end

local cost_fn = G._compute_repair_dead_cost
check("goals exposes the test hook", type(cost_fn) == "function", type(cost_fn))

local state = { tick = 13429 }   -- no perc: no enemy tanks, no snipe term
local pill = { mx = 126, my = 140 }
local saved = C.REPAIR_DEAD_COST_EUCLID

-- ── 1. knob on: the diagonal case ────────────────────────────────────────
print("1. REPAIR_DEAD_COST_EUCLID on: (143,115) -> (126,140)")
C.REPAIR_DEAD_COST_EUCLID = true
lines = {}
local on = cost_fn(state, {}, {}, pill, 143, 115)
local line_tiles = math.sqrt(17 * 17 + 25 * 25)
local want_on, dist_on, terr_on = by_hand(line_tiles)
check("straight line is about 30.2 tiles", near(line_tiles, 30.23, 0.01), line_tiles)
check("cost = by-hand straight-line cost", near(on, want_on, 0.01), on)
check("dist term about 8,425 (knee 132 + 30 x (2^8.12 - 1))",
      near(dist_on, 8425, 5), dist_on)
check("terrain term = (500 - 30.2 x 16) x 0.1, about 1.6",
      near(terr_on, (WALK - line_tiles * 16) * 0.1, 0.01), terr_on)
if HAS_PRINT2 then
  check("print2 line shows tiles=30.2 line",
        lines[#lines] and lines[#lines]:find("tiles=30.2 line", 1, true) ~= nil, lines[#lines])
end

-- ── 2. knob off: Manhattan, the old cost ─────────────────────────────────
print("2. REPAIR_DEAD_COST_EUCLID off: Manhattan")
C.REPAIR_DEAD_COST_EUCLID = false
lines = {}
local off = cost_fn(state, {}, {}, pill, 143, 115)
local want_off, dist_off, terr_off = by_hand(42)
check("cost = by-hand Manhattan cost (42 tiles)", near(off, want_off, 0.01), off)
check("dist term = 491,622", near(dist_off, 491622, 0.01), dist_off)
check("terrain term 0 (500 < 42 x 16)", terr_off == 0, terr_off)
check("old cost = 40 + 491,622 = 491,662", near(off, 491662, 0.01), off)
if HAS_PRINT2 then
  check("print2 line shows tiles=42.0 manh",
        lines[#lines] and lines[#lines]:find("tiles=42.0 manh", 1, true) ~= nil, lines[#lines])
end
check("on is about 58x cheaper than off", off / on > 50, off / on)

-- ── 3. straight trip: same either way ────────────────────────────────────
print("3. a straight trip (20 tiles east) costs the same either way")
C.REPAIR_DEAD_COST_EUCLID = true
local s_on = cost_fn(state, {}, {}, pill, 146, 140)
C.REPAIR_DEAD_COST_EUCLID = false
local s_off = cost_fn(state, {}, {}, pill, 146, 140)
check("straight trip: on == off", near(s_on, s_off, 1e-6), s_on .. " vs " .. s_off)

-- ── 4. unreachable still rejects ─────────────────────────────────────────
print("4. unreachable pill")
C.REPAIR_DEAD_COST_EUCLID = true
local w0 = WALK
WALK = -1
check("walk sim -1 -> math.huge", cost_fn(state, {}, {}, pill, 143, 115) == math.huge, "?")
WALK = w0

C.REPAIR_DEAD_COST_EUCLID = saved

-- ── 5. knobs ─────────────────────────────────────────────────────────────
print("5. knobs")
check("default true (HELM)", C.REPAIR_DEAD_COST_EUCLID == true, C.REPAIR_DEAD_COST_EUCLID)
check("KEEL false", C.PRESETS.keel.REPAIR_DEAD_COST_EUCLID == false,
      C.PRESETS.keel.REPAIR_DEAD_COST_EUCLID)
check("MAST false", C.PRESETS.mast.REPAIR_DEAD_COST_EUCLID == false,
      C.PRESETS.mast.REPAIR_DEAD_COST_EUCLID)
local found = false
for _, n in ipairs(require("pool_render").C_NAMES) do
  if n == "REPAIR_DEAD_COST_EUCLID" then found = true end
end
check("pool_render C_NAMES lists it", found, found)

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
