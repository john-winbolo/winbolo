-- =========================================================================
-- test_place_front_near_cheb.lua -- standalone unit tests (2026-12-13) for
-- C.PLACE_FRONT_NEAR_CHEB (pill_portfolio.near_front_place, classify with
-- placing = true, goals.lua sc3 beyond-front test).
--
-- Recorded case (hvm7 g16, 20261213_123238_1_part3of32, bot1, t=11147):
-- (126,135) has influence 14 and its west neighbour (125,135) is on the
-- front band, but FRONT_NEAR_RADIUS_PLACE = 0 called it "back", so PSV2
-- dropped it. With the knob on, a placement tile counts as "front" when a
-- band tile is within PLACE_FRONT_NEAR_CHEB_R (1), Chebyshev (diagonals
-- count as 1). Existing pills (FRONT_NEAR_RADIUS 3) are not changed.
--
-- The C front tests (braincore.c cpf_on_front_line / cpf_near_front,
-- PP_FRONT_C) are stood in for by Lua copies of the C loops on the same
-- grid, so the test runs the C path and the Lua path and compares them.
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_place_front_near_cheb.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

-- The influence grid (key y * 256 + x), read by cpf.influence_at through
-- the cpf_influence_at global, as in the game.
local GRID = {}
local function inf(x, y) return GRID[math.floor(y) * 256 + math.floor(x)] or 0 end
_G.cpf_influence_at = function(x, y) return inf(x, y) end
-- braincore.c cpfOnFrontLine / l_cpf_near_front, line for line.
local C_CALLS = 0
local function c_on_front(tx, ty)
  C_CALLS = C_CALLS + 1
  if tx < 1 or tx > 254 or ty < 1 or ty > 254 then return false end
  local x, y = math.floor(tx), math.floor(ty)
  local v = inf(x, y)
  if v == 0 then return false end
  local n, s = inf(x, math.floor(ty - 1)), inf(x, math.floor(ty + 1))
  local w, e = inf(math.floor(tx - 1), y), inf(math.floor(tx + 1), y)
  if v > 0 then return n < 0 or s < 0 or w < 0 or e < 0 end
  return n > 0 or s > 0 or w > 0 or e > 0
end
_G.cpf_on_front_line = c_on_front
_G.cpf_near_front = function(mx, my, r)
  local r2 = r * r
  local dy = -r
  while dy <= r do
    local dx = -r
    while dx <= r do
      if dx * dx + dy * dy <= r2 and c_on_front(mx + dx, my + dy) then return true end
      dx = dx + 1
    end
    dy = dy + 1
  end
  return false
end
_G.cpf_neg_neighbours = function(mx, my)
  local n = 0
  for dy = -1, 1 do for dx = -1, 1 do
    if not (dx == 0 and dy == 0) and inf(mx + dx, my + dy) < 0 then n = n + 1 end
  end end
  return n
end

local C  = require("constants")
local PP = require("pill_portfolio")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end
local function cls(x, y) return (PP.classify(x, y, false, true)) end

-- ── 0. knobs ─────────────────────────────────────────────────────────────
print("0. knobs")
check("PLACE_FRONT_NEAR_CHEB default true", C.PLACE_FRONT_NEAR_CHEB == true)
check("PLACE_FRONT_NEAR_CHEB_R = 1", C.PLACE_FRONT_NEAR_CHEB_R == 1)
check("keel off", C.PRESETS.keel.PLACE_FRONT_NEAR_CHEB == false)
check("mast off", C.PRESETS.mast.PLACE_FRONT_NEAR_CHEB == false)
check("FRONT_NEAR_RADIUS unchanged (3)", C.FRONT_NEAR_RADIUS == 3)
check("FRONT_NEAR_RADIUS_PLACE unchanged (0)", C.FRONT_NEAR_RADIUS_PLACE == 0)
C.PP_FRONT_C = true

-- ── 1. the recorded case: band on the west neighbour ─────────────────────
-- Our ground (+14) from x = 125 east, the enemy's (-5) west of it, rows
-- 130..140. The band: x = 125 (ours, west neighbour negative) and x = 124.
print("1. recorded: (126,135), band on (125,135)")
for y = 130, 140 do
  for x = 118, 132 do GRID[y * 256 + x] = (x >= 125) and 14 or -5 end
end
check("(125,135) is on the band", PP.on_front_line(125, 135) == true)
check("(126,135) is not on the band", PP.on_front_line(126, 135) == false)
check("(126,135) is front (Chebyshev 1)", cls(126, 135) == "front", cls(126, 135))
check("(127,135) is back (2 from the band)", cls(127, 135) == "back", cls(127, 135))
C.PLACE_FRONT_NEAR_CHEB = false
check("knob off: (126,135) is back (old rule)", cls(126, 135) == "back", cls(126, 135))
check("knob off: (125,135) is front (on the band)", cls(125, 135) == "front", cls(125, 135))
C.PLACE_FRONT_NEAR_CHEB = true
check("existing pill (placing false) at (127,135): front (radius 3)",
      (PP.classify(127, 135, false, false)) == "front")
check("existing pill at (129,135): back (4 from the band)",
      (PP.classify(129, 135, false, false)) == "back")

-- ── 2. a diagonal counts as 1 ────────────────────────────────────────────
-- One band pair only: (125,134) +5 with (124,134) -5 west of it.
print("2. diagonal: band tile only at (125,134)")
GRID = {}
GRID[134 * 256 + 125] = 5
GRID[134 * 256 + 124] = -5
GRID[135 * 256 + 126] = 14
check("(125,134) on the band", PP.on_front_line(125, 134) == true)
check("Euclidean r = 1 misses the diagonal", PP.near_front(126, 135, 1) == false)
check("near_front_place (126,135): true", PP.near_front_place(126, 135) == true)
check("(126,135) front", cls(126, 135) == "front", cls(126, 135))
check("(127,136) is 2 away (Chebyshev): not near", PP.near_front_place(127, 136) == false)

-- ── 3. Lua path = C path, on a mixed grid ────────────────────────────────
print("3. Lua and C answers are the same")
GRID = {}
local seed = 12345
local function rnd()
  seed = (seed * 1103515245 + 12345) % 2147483648
  return seed
end
for y = 100, 140 do
  for x = 100, 140 do
    local r = rnd() % 7
    GRID[y * 256 + x] = (r == 0) and 0 or (r <= 3 and (r * 7) or -(r * 3))
  end
end
local same, cats_same, n = true, true, 0
local diff
for y = 99, 141 do
  for x = 99, 141 do
    C.PP_FRONT_C = true
    C_CALLS = 0
    local a, ca = PP.near_front_place(x, y), cls(x, y)
    local used_c = C_CALLS > 0
    C.PP_FRONT_C = false
    C_CALLS = 0
    local b, cb = PP.near_front_place(x, y), cls(x, y)
    if C_CALLS ~= 0 then used_c = false end
    if a ~= b then same = false; diff = diff or string.format("(%d,%d)", x, y) end
    if ca ~= cb then cats_same = false; diff = diff or string.format("cat (%d,%d)", x, y) end
    if not used_c then same = false; diff = diff or "C path not taken" end
    n = n + 1
  end
end
check(string.format("near_front_place: C = Lua on %d tiles", n), same, diff)
check("classify(placing): C = Lua", cats_same, diff)
C.PP_FRONT_C = true
C.PLACE_FRONT_NEAR_CHEB = false
local same_off = true
for y = 99, 141 do
  for x = 99, 141 do
    if PP.near_front_place(x, y) ~= PP.near_front(x, y, 0) then same_off = false end
  end
end
check("knob off: near_front_place = near_front(r 0) everywhere", same_off)
C.PLACE_FRONT_NEAR_CHEB = true

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
