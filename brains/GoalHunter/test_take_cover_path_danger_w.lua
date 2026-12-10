-- =========================================================================
-- test_take_cover_path_danger_w.lua -- standalone unit tests (2026-12-09)
-- for C.TAKE_COVER_PATH_DANGER_W (Andrew approved 0.05).
-- Debug session 20261208_222708_5_lenovo_watch_oil bot1 t=89847 (brain
-- tick, 29:57): tank at (126,125) beside enemy pill #9 (125,125).
--   pick (125,124): safety -8.4, travel 283  -> old adj -178.2
--   safe (126,134): safety 19.0, travel 539  -> old adj -304.4
-- The log has no terrain/danger split. Test split, from the scan's own
-- prices (grass 2.0 per tile, 1.41 on a diagonal step):
--   pick: 1 diagonal grass step = terrain 2.82, path danger 280.18
--   safe: 9 straight grass steps = terrain 18.0, path danger 521.0
-- Knob on (0.05):
--   pick adj = -8.4 - 0.6*2.82 - 0.05*280.18 = -24.101
--   safe adj = 19.0 - 0.6*18.0 - 0.05*521.0 = -17.850   (safe wins by 6.251)
-- Knob off (false): the old -178.2 vs -304.4 (pick wins by 126.2).
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_take_cover_path_danger_w.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local function cap() end
package.loaded["print2"] = cap
_G.print2 = cap
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.cpf_influence_at = function() return 0 end
_G.cpf_dijkstra_next_step = _G.cpf_dijkstra_next_step or function() return nil end
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.get_terrain = function() return 7 end   -- grass everywhere
_G.cpf_dijkstra_trace_path = function() return nil end
_G.OBJECT_TANK, _G.OBJECT_SHOT = _G.OBJECT_TANK or 0, _G.OBJECT_SHOT or 1

-- Path search stubs: Dijkstra totals and the danger part per destination.
local TMX, TMY = 126, 125
local DIJ = {}      -- key -> { total, path_danger }
local function key(x, y) return y * 256 + x end
_G.cpf_dijkstra_lookup_by_kind = function(_, x, y)
  local e = DIJ[key(x, y)]
  return e and e[1] or 1e30
end
_G.cpf_dijkstra_trace_path_by_kind = function(_, x, y)
  if not DIJ[key(x, y)] then return nil end
  return { TMX, TMY, x, y }
end
_G.cpf_danger_at = function() return 100 end
local SUB_TBL
_G.cpf_dijkstra_lookup_subtract_by_kind = function(_, x, y, _, tbl)
  SUB_TBL = tbl
  local e = DIJ[key(x, y)]
  return e[1] - e[2]
end
local ASTAR_TOTAL, ASTAR_PATH = 1e30, nil
_G.cpf_cost_to = function() return ASTAR_TOTAL end
_G.cpf_trace_last_search = function() return ASTAR_PATH or {} end

local C      = require("constants")
local cpf    = require("cpathfinder")
local G      = require("goals")
local danger = require("danger")
local threat = require("threat")
G.warm_ready = function() return true end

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
local function near(a, b) return a and math.abs(a - b) < 1e-6 end

-- ── 0. knob ──────────────────────────────────────────────────────────────
print("0. knob")
check("TAKE_COVER_PATH_DANGER_W default 0.05", C.TAKE_COVER_PATH_DANGER_W == 0.05)
check("TAKE_COVER_PATH_DANGER default true", C.TAKE_COVER_PATH_DANGER == true)
check("keel: switch false", C.PRESETS.keel.TAKE_COVER_PATH_DANGER == false)
check("mast: switch false", C.PRESETS.mast.TAKE_COVER_PATH_DANGER == false)
-- Every preset value must have its constant's type: init.lua _cfg_set
-- refuses a type change, so a false on a number knob would be IGNORED.
do
  local bad = {}
  for pn, t in pairs(C.PRESETS) do
    for k, v in pairs(t) do
      if k ~= "by_difficulty" and C[k] ~= nil and type(C[k]) ~= type(v) then
        bad[#bad + 1] = pn .. "." .. k
      end
    end
  end
  check("no preset value with the wrong type", #bad == 0, table.concat(bad, " "))
end
do
  local seen = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do seen[n] = true end
  check("C_NAMES has TAKE_COVER_PATH_DANGER_W", seen.TAKE_COVER_PATH_DANGER_W)
  check("C_NAMES has TAKE_COVER_PATH_DANGER", seen.TAKE_COVER_PATH_DANGER)
end

-- ── 1. the travel price, game numbers ────────────────────────────────────
print("1. t=89847 pick vs safe spot, price only")
local PICK = { mx = 125, my = 124, safety = -8.4, travel = 283, pd = 283 - 2.82 }
local SAFE = { mx = 126, my = 134, safety = 19.0, travel = 539, pd = 539 - 18.0 }
do
  local pa = PICK.safety - G.tc_travel_cost(PICK.travel, PICK.pd)
  local sa = SAFE.safety - G.tc_travel_cost(SAFE.travel, SAFE.pd)
  print(string.format("     knob on : pick adj %.3f, safe adj %.3f, margin %+.3f",
                      pa, sa, sa - pa))
  check("knob on: pick adj -24.101", near(pa, -24.101), pa)
  check("knob on: safe adj -17.850", near(sa, -17.85), sa)
  check("knob on: safe wins by 6.251", near(sa - pa, 6.251), sa - pa)
  C.TAKE_COVER_PATH_DANGER = false
  pa = PICK.safety - G.tc_travel_cost(PICK.travel, PICK.pd)
  sa = SAFE.safety - G.tc_travel_cost(SAFE.travel, SAFE.pd)
  print(string.format("     knob off: pick adj %.3f, safe adj %.3f, margin %+.3f",
                      pa, sa, sa - pa))
  check("knob off: pick adj -178.2", near(pa, -178.2), pa)
  check("knob off: safe adj -304.4", near(sa, -304.4), sa)
  check("knob off: pick wins by 126.2", near(pa - sa, 126.2), pa - sa)
  C.TAKE_COVER_PATH_DANGER = true
end

-- ── 2. smart_cost_split ──────────────────────────────────────────────────
print("2. smart_cost_split")
DIJ[key(PICK.mx, PICK.my)] = { PICK.travel, PICK.pd }
DIJ[key(SAFE.mx, SAFE.my)] = { SAFE.travel, SAFE.pd }
do
  local tv, pd, src = cpf.smart_cost_split(cpf.KIND_NORMAL, TMX, TMY, 126, 134, 0, 32, 0, 0, 40)
  check("dij: total 539", tv == 539, tv)
  check("dij: path danger 521", near(pd, 521), pd)
  check("dij: src dij", src == "dij", src)
  check("dij: path tiles carry danger_at", SUB_TBL and SUB_TBL[key(126, 134)] == 100
        and SUB_TBL[key(TMX, TMY)] == 100, SUB_TBL)
  -- A* fallback: one diagonal grass step (speed 12) with danger 100:
  -- 100 * 16/12 * 1.41 = 188.0
  ASTAR_TOTAL, ASTAR_PATH = 200, { TMX, TMY, 127, 124 }
  tv, pd, src = cpf.smart_cost_split(cpf.KIND_NORMAL, TMX, TMY, 127, 124, 0, 32, 0, 0, 40)
  check("astar: total 200", tv == 200, tv)
  check("astar: path danger 188.0", near(pd, 188.0), pd)
  check("astar: src astar", src == "astar", src)
  ASTAR_TOTAL = 150
  tv, pd = cpf.smart_cost_split(cpf.KIND_NORMAL, TMX, TMY, 127, 124, 0, 32, 0, 0, 40)
  check("astar: clamped to total", pd == 150, pd)
  ASTAR_TOTAL, ASTAR_PATH = 1e30, nil
end

-- ── 3. the scan picks the safe spot (knob on) / the pick (knob off) ─────
print("3. find_cover_tile")
-- This section prices TAKE_COVER_PATH_DANGER_W alone (armour 10 here):
-- TAKE_COVER_LETHAL_PATH (armour-scaled weight, lethal path reject) has
-- its own test (test_take_cover_lethal_path.lua).
C.TAKE_COVER_LETHAL_PATH = false
-- Own pill at (124,123): (125,124) is one of its neighbours. Cover 3 on
-- every tile (cover_weight 3 = the cap), no tanks; threat.pill_at sets
-- each safety: 24 - 0.15*expo.
danger.cover_weight = function() return 3 end
local EXPO = { [key(TMX, TMY)] = 214, [key(125, 124)] = 216, [key(126, 134)] = 100 / 3 }
threat.pill_at = function(x, y) return EXPO[key(x, y)] or 0 end
local function scan()
  local state = { tick = 89847, perc = { enemy_tanks = {} } }
  local world = { pills = { [1] = { mx = 124, my = 123, owner = "friendly", health = 15 } },
                  bases = {} }
  local info = { player_number = 1, objects = {}, inboat = false,
                 shells = 17, trees = 8, mines = 11, armour = 10 }
  return G.find_cover_tile(state, world, info, TMX, TMY)
end
do
  local here, best, _, cands = scan()
  check("here -8.1", near(here.safety, -8.1), here.safety)
  local pick, safe
  for _, c in ipairs(cands) do
    if not c.reject and c.mx == 125 and c.my == 124 then pick = c end
    if not c.reject and c.mx == 126 and c.my == 134 then safe = c end
  end
  check("both spots reachable", pick and safe)
  print(string.format("     knob on : pick adj %.3f, safe adj %.3f, margin %+.3f",
                      pick.adj, safe.adj, safe.adj - pick.adj))
  check("knob on: best is (126,134)", best.mx == 126 and best.my == 134,
        best.mx .. "," .. best.my)
  check("knob on: safe adj -17.850", near(safe.adj, -17.85), safe.adj)
  check("knob on: pick adj -24.101", near(pick.adj, -24.101), pick.adj)
  check("knob on: path_danger kept on the row", near(best.path_danger, 521), best.path_danger)

  C.TAKE_COVER_PATH_DANGER = false
  here, best, _, cands = scan()
  for _, c in ipairs(cands) do
    if not c.reject and c.mx == 125 and c.my == 124 then pick = c end
    if not c.reject and c.mx == 126 and c.my == 134 then safe = c end
  end
  print(string.format("     knob off: pick adj %.3f, safe adj %.3f, margin %+.3f",
                      pick.adj, safe.adj, safe.adj - pick.adj))
  check("knob off: best is (125,124)", best.mx == 125 and best.my == 124,
        best.mx .. "," .. best.my)
  check("knob off: pick adj -178.2", near(pick.adj, -178.2), pick.adj)
  check("knob off: safe adj -304.4", near(safe.adj, -304.4), safe.adj)
  check("knob off: no path_danger", best.path_danger == nil, best.path_danger)
  C.TAKE_COVER_PATH_DANGER = true
end

C.TAKE_COVER_LETHAL_PATH = true

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
