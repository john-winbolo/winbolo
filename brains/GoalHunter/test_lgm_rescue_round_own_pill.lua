-- =========================================================================
-- test_lgm_rescue_round_own_pill.lua -- standalone unit tests for knob
-- C.LGM_RESCUE_ROUND_OWN_PILL (2026-12-13): our own live pill stands
-- between the stranded builder and the tank, so he cannot walk in.
-- steering.rescue_round_step finds a 4-way route round the pill to the
-- nearest square his straight walk reaches.
-- The g47 shape (hvm4 g47 bcb p0): builder (141,127), our pill (141,128),
-- tank (141,129), our pill (142,129), forest around.
-- No engine: get_terrain reads a table (grass unless set).
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_lgm_rescue_round_own_pill.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C = require("constants")
local TMAP = {}
_G.TERRAIN_MASK = 0x0F
_G.TERRAIN_MINE_FLAG = 0x40
_G.get_terrain = function(mx, my) return TMAP[my * 256 + mx] or C.T_GRASS end
local S = require("steering")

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

local function world_with(pills, bases)
  local w = { pill_at = {}, base_at = {} }
  for _, p in ipairs(pills or {}) do
    local pill = { mx = p[1], my = p[2], health = p[4] or 15, owner = p[3] }
    w.pill_at[p[2] * 256 + p[1]] = { { pill = pill } }
  end
  for _, b in ipairs(bases or {}) do
    w.base_at[b[2] * 256 + b[1]] = { base = { mx = b[1], my = b[2], owner = b[3], health = b[4] or 10 } }
  end
  return w
end

local function info_at(bx, by, tx, ty, inboat)
  return { man_x = bx * 256 + 128, man_y = by * 256 + 128,
           tankx = tx * 256 + 128, tanky = ty * 256 + 128, inboat = inboat }
end

local function s(a, b) return tostring(a) .. "," .. tostring(b) end

print("knob defaults")
check("LGM_RESCUE_ROUND_OWN_PILL on (HELM)", C.LGM_RESCUE_ROUND_OWN_PILL == true,
      C.LGM_RESCUE_ROUND_OWN_PILL)
check("PRESETS.mast off", C.PRESETS.mast.LGM_RESCUE_ROUND_OWN_PILL == false,
      C.PRESETS.mast.LGM_RESCUE_ROUND_OWN_PILL)
check("PRESETS.keel off", C.PRESETS.keel.LGM_RESCUE_ROUND_OWN_PILL == false,
      C.PRESETS.keel.LGM_RESCUE_ROUND_OWN_PILL)

print("g47 shape: our pill between builder and tank, our pill beside the tank")
-- Forest everywhere near, as on Bobs Country Bunker; the builder's row is grass.
TMAP = {}
for y = 120, 135 do for x = 134, 148 do TMAP[y * 256 + x] = C.T_FOREST end end
for x = 140, 146 do TMAP[127 * 256 + x] = C.T_GRASS end
local w = world_with({ { 141, 128, "friendly" }, { 142, 129, "friendly" } })
local clear, own = S.rescue_line_clear(w, 141, 127, 141, 129)
check("line builder -> tank blocked", clear == false, clear)
check("blocked by our own pill", own == true, own)
local nx, ny, gx, gy = S.rescue_round_step(info_at(141, 127, 141, 129), w)
check("first step west (140,129), not at the pill corner", nx == 140 and ny == 129, s(nx, ny))
check("drives to a square his walk reaches", gx ~= nil and S.rescue_line_clear(w, 141, 127, gx, gy),
      s(gx, gy))
check("that square is not diagonal past the pill (140,128)", not (gx == 140 and gy == 128), s(gx, gy))
-- Walk the route: every step is 4-way and never onto a pill.
local tx, ty, steps, ok = 141, 129, 0, true
while steps < 20 do
  local ax, ay = S.rescue_round_step(info_at(141, 127, tx, ty), w)
  if not ax then break end
  if math.abs(ax - tx) + math.abs(ay - ty) ~= 1 then ok = false end
  if w.pill_at[ay * 256 + ax] then ok = false end
  tx, ty, steps = ax, ay, steps + 1
end
check("route is 4-way steps off every pill", ok, ok)
check("route ends where the builder can walk in", S.rescue_line_clear(w, 141, 127, tx, ty), s(tx, ty))
check("route is short (2 or 3 steps)", steps >= 2 and steps <= 3, steps)

print("not our pill: an enemy pill in the way is left to the normal rescue")
w = world_with({ { 141, 128, "hostile" }, { 142, 129, "friendly" } })
nx = S.rescue_round_step(info_at(141, 127, 141, 129), w)
check("hostile pill = nil", nx == nil, nx)

print("clear line: nothing to do")
w = world_with({ { 143, 128, "friendly" } })
nx = S.rescue_round_step(info_at(141, 127, 141, 129), w)
check("no pill on the line = nil", nx == nil, nx)

print("dead pill does not block")
w = world_with({ { 141, 128, "friendly", 0 } })
nx = S.rescue_round_step(info_at(141, 127, 141, 129), w)
check("dead pill = nil", nx == nil, nx)

print("diagonal past one pill corner is open for the builder")
TMAP = {}
w = world_with({ { 141, 128, "friendly" } })
clear = S.rescue_line_clear(w, 141, 127, 140, 128)
check("one corner free = clear", clear == true, clear)
w = world_with({ { 141, 128, "friendly" }, { 140, 127, "friendly" } })
clear, own = S.rescue_line_clear(w, 141, 127, 140, 128)
check("both corners pills = blocked", clear == false and own == true, s(clear, own))

print("in a boat or far off: nil")
w = world_with({ { 141, 128, "friendly" } })
check("in boat = nil", S.rescue_round_step(info_at(141, 127, 141, 129, true), w) == nil)
w = world_with({ { 141, 128, "friendly" } })
local far = C.TANK_COMBAT_ENGAGE_RANGE + 1
check("farther than TANK_COMBAT_ENGAGE_RANGE = nil",
      S.rescue_round_step(info_at(141, 127 - far, 141, 129), w) == nil)

print("walled in by pills all round the tank side: no square = nil")
TMAP = {}
for y = 120, 135 do for x = 134, 148 do TMAP[y * 256 + x] = C.T_BUILDING end end
TMAP[127 * 256 + 141] = C.T_GRASS
TMAP[129 * 256 + 141] = C.T_GRASS
w = world_with({ { 141, 128, "friendly" } })
check("no route = nil", S.rescue_round_step(info_at(141, 127, 141, 129), w) == nil)

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
