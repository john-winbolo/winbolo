-- =========================================================================
-- test_lgm_sea_kill.lua -- standalone unit tests for knob C.LGM_SEA_KILL
-- (2026-12-13): our builder on a deep sea square, tank not in a boat.
-- The engine gives him speed 0 there (lgm.c lgmReturnStepCore), so he
-- never walks home; goals.lgm_walled_kind answers "on_sea" and
-- goals.lgm_sea_stand picks the land square the tank shoots him from.
-- No engine: get_terrain reads a table (grass unless set), and the
-- Dijkstra slate lookup reads a table too (unset = not reached).
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_lgm_sea_kill.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C   = require("constants")

local TMAP, DIJ = {}, {}
_G.TERRAIN_MASK = 0x0F
_G.TERRAIN_MINE_FLAG = 0x40
_G.get_terrain = function(mx, my) return TMAP[my * 256 + mx] or C.T_GRASS end
_G.cpf_dijkstra_lookup_by_kind = function(kind, x, y, boat)
  return DIJ[y * 256 + x] or 1e30
end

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

-- Deep sea everywhere in a box, land (grass) outside it. Every land square
-- is reached by the slate at a cost of its straight distance to (tmx,tmy).
local function sea_box(x0, y0, x1, y1, tmx, tmy)
  TMAP, DIJ = {}, {}
  for y = y0, y1 do
    for x = x0, x1 do TMAP[y * 256 + x] = C.T_DEEPSEA end
  end
  for y = y0 - 12, y1 + 12 do
    for x = x0 - 12, x1 + 12 do
      if not TMAP[y * 256 + x] then
        DIJ[y * 256 + x] = math.sqrt((x - tmx) ^ 2 + (y - tmy) ^ 2) * 10
      end
    end
  end
end

local function run(mx, my, tmx, tmy, inboat)
  local state = {}
  local info = { man_x = mx * 256 + 128, man_y = my * 256 + 128,
                 tankx = tmx * 256 + 128, tanky = tmy * 256 + 128,
                 inboat = inboat }
  local k = G.lgm_walled_kind(state, info, tmx, tmy)
  return k, state.lgm_sea_mx, state.lgm_sea_my
end

print("knob defaults")
check("LGM_SEA_KILL on (HELM)", C.LGM_SEA_KILL == true, C.LGM_SEA_KILL)
check("PRESETS.mast off", C.PRESETS.mast.LGM_SEA_KILL == false,
      C.PRESETS.mast.LGM_SEA_KILL)
check("PRESETS.keel off", C.PRESETS.keel.LGM_SEA_KILL == false,
      C.PRESETS.keel.LGM_SEA_KILL)

print("g16 shape: builder one square into the sea, tank on the shore")
-- Sea from y=142 down; tank at (140,141) on land, builder at (140,142).
sea_box(120, 142, 160, 160, 140, 141)
local k, sx, sy = run(140, 142, 140, 141, false)
check("on deep sea = on_sea", k == "on_sea", k)
check("stand square = the tank's own square (already in reach)",
      sx == 140 and sy == 141, tostring(sx) .. "," .. tostring(sy))

print("g10 shape: builder deep in the sea, tank far off")
-- Builder at (140,150): 8 squares into the sea, land 8 squares away at y=141.
-- Nothing within 7 squares is land, so there is no stand square: nil.
local k2 = run(140, 150, 140, 135, false)
check("no land within TANK_COMBAT_ENGAGE_RANGE = nil", k2 == nil, k2)
-- Builder at (140,147): land at y=141 is 6 squares away. Tank at (130,135).
sea_box(120, 142, 160, 160, 130, 135)
local k3, sx3, sy3 = run(140, 147, 130, 135, false)
check("land within range = on_sea", k3 == "on_sea", k3)
check("stand square is on land", sy3 ~= nil and sy3 <= 141,
      tostring(sx3) .. "," .. tostring(sy3))
check("stand square within range of him",
      sx3 and ((sx3 - 140) ^ 2 + (sy3 - 147) ^ 2) <= C.TANK_COMBAT_ENGAGE_RANGE ^ 2,
      tostring(sx3) .. "," .. tostring(sy3))
check("stand square is the slate's cheapest (nearest the tank)",
      sx3 and sx3 < 140, tostring(sx3) .. "," .. tostring(sy3))

print("squares the slate has not reached are left out")
sea_box(120, 142, 160, 160, 140, 141)
DIJ = { [141 * 256 + 144] = 50 }
local k4, sx4, sy4 = run(140, 143, 130, 130, false)
check("only reached square picked", k4 == "on_sea" and sx4 == 144 and sy4 == 141,
      tostring(k4) .. " " .. tostring(sx4) .. "," .. tostring(sy4))

print("tank in a boat: he walks to the boat, not walled")
sea_box(120, 142, 160, 160, 140, 141)
local k5 = run(140, 142, 140, 141, true)
check("tank in boat = nil", k5 == nil, k5)

print("knob off")
C.LGM_SEA_KILL = false
local k6, sx6 = run(140, 142, 140, 141, false)
check("LGM_SEA_KILL off = nil", k6 == nil, k6)
check("LGM_SEA_KILL off: no stand square", sx6 == nil, sx6)
C.LGM_SEA_KILL = true

print("shallow water is not deep sea")
sea_box(120, 142, 160, 160, 140, 141)
TMAP[142 * 256 + 140] = C.T_RIVER
local k7 = run(140, 142, 140, 141, false)
check("river square = not on_sea", k7 ~= "on_sea", k7)

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
