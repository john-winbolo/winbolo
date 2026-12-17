-- =========================================================================
-- test_take_cover_need_safer_pick.lua -- standalone unit tests (2026-12-09)
-- for C.TAKE_COVER_NEED_SAFER_PICK.
-- Debug session 20261208_222708_5_lenovo_watch_oil bot1 t=89847 (brain
-- tick, 29:57): tank at (126,125) beside enemy pill #9 (125,125).
--   here (126,125): cover 3.00*8 - expo 114*0.15 - enemy 0.75*20 = -8.1
--   pick (125,124): cover 3.00*8 - expo 116*0.15 - enemy 0.75*20 = -8.4
--   margin -0.4, trig=panic_no_build, cost 10 -> beat flee_to_base 95.0.
-- Wanted: knob on = no bid when the pick is not safer (margin <= 0);
-- a safer pick keeps the floor; knob off = the old floor bid.
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_take_cover_need_safer_pick.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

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
_G.cpf_dijkstra_lookup_by_kind = function() return 100 end
_G.cpf_influence_at = function() return 0 end
_G.cpf_dijkstra_next_step = _G.cpf_dijkstra_next_step or function() return nil end
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.get_terrain = function() return 7 end
_G.cpf_dijkstra_trace_path = function() return nil end
_G.OBJECT_TANK, _G.OBJECT_SHOT = _G.OBJECT_TANK or 0, _G.OBJECT_SHOT or 1

local C      = require("constants")
local G      = require("goals")
local danger = require("danger")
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

local NOW = 89847
local TMX, TMY = 126, 125

-- The scan result, as recorded (terms only; the scan itself is stubbed).
local function terms(mx, my, cover, expo, enemy)
  local t = { mx = mx, my = my, cover = cover, cover_n = 5, cover_hot = 2,
              expo = expo, enemy = enemy, n_enemy = 1, enemy_far = 0,
              n_enemy_far = 0, ally = 0, n_ally = 0, closer = false }
  t.safety = C.TAKE_COVER_W_COVER * cover - C.TAKE_COVER_W_EXPO * expo
           - C.TAKE_COVER_W_ENEMY * enemy
  return t
end
local HERE = terms(TMX, TMY, 3.00, 114, 0.75)
local function stub_scan(best)
  G.find_cover_tile = function()
    best.travel, best.pick = 283, true
    return HERE, best, 283, { best }, nil
  end
end

-- Panic fires, the build is blocked because the builder is out.
danger.panic_scores = function() return true, 20.0, "test" end
danger.should_panic_build = function() return false, nil, "lgm_out" end

local function state()
  return { tick = NOW, vuln = 37.5, imdanger = 20.0,
           perc = { enemy_tanks = { { id = 3, mx = 132, my = 120 } } } }
end
local function info()
  return { player_number = 1, allies = 0x2, num_players = 4, objects = {},
           tankx = TMX * 256 + 128, tanky = TMY * 256 + 128,
           man_status = 2, trees = 8, shells = 17, mines = 11, armour = 10,
           carried_pills = 0 }
end
local function world() return { pills = {}, bases = {}, tanks = {} } end

local function run(best)
  stub_scan(best)
  LOG = {}
  return G._eval_take_cover(state(), world(), info(), TMX, TMY, false, 28)
end

-- ── 0. knob ──────────────────────────────────────────────────────────────
print("0. knob")
check("TAKE_COVER_NEED_SAFER_PICK default true", C.TAKE_COVER_NEED_SAFER_PICK == true)
check("keel = false", C.PRESETS.keel.TAKE_COVER_NEED_SAFER_PICK == false)
check("mast = false", C.PRESETS.mast.TAKE_COVER_NEED_SAFER_PICK == false)
do
  local seen = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do seen[n] = true end
  check("C_NAMES has TAKE_COVER_NEED_SAFER_PICK", seen.TAKE_COVER_NEED_SAFER_PICK)
end

-- ── 1. the incident: pick (125,124) is worse than here ──────────────────
print("1. t=89847 pick worse than here")
do
  local worse = terms(125, 124, 3.00, 116, 0.75)
  check("here -8.1", math.abs(HERE.safety - (-8.1)) < 1e-9, HERE.safety)
  check("pick -8.4", math.abs(worse.safety - (-8.4)) < 1e-9, worse.safety)
  local r = run(worse)
  check("knob on: rejected", r.cost >= C.TAKE_COVER_REJECT_COST, r.cost)
  check("knob on: reason no_gain", r._reject == "no_gain", r._reject)
  check("knob on: trigger no_gain", r.goal._tc_trigger == "no_gain", r.goal._tc_trigger)

  C.TAKE_COVER_NEED_SAFER_PICK = false
  r = run(terms(125, 124, 3.00, 116, 0.75))
  check("knob off: old floor 10", r.cost == C.TAKE_COVER_HAUL_FLOOR, r.cost)
  check("knob off: panic_no_build", r.goal._tc_trigger == "panic_no_build", r.goal._tc_trigger)
  C.TAKE_COVER_NEED_SAFER_PICK = true
end

-- ── 2. equal safety is not cover ─────────────────────────────────────────
print("2. margin 0")
do
  local same = terms(127, 124, 3.00, 114, 0.75)
  local r = run(same)
  check("margin 0: rejected", r._reject == "no_gain", r._reject)
end

-- ── 3. a safer pick keeps the panic floor ────────────────────────────────
print("3. pick safer than here")
do
  -- (126,134) from the same scan: cover 3.00, expo 0, enemy 0.25 = 19.0.
  local safe = terms(126, 134, 3.00, 0, 0.25)
  check("safe tile 19.0", math.abs(safe.safety - 19.0) < 1e-9, safe.safety)
  local r = run(safe)
  check("floor 10 kept", r.cost == C.TAKE_COVER_HAUL_FLOOR, r.cost)
  check("trigger panic_no_build", r.goal._tc_trigger == "panic_no_build", r.goal._tc_trigger)
end

-- ── 4. bad_ground with a worse pick: no bid above 60 any more ───────────
print("4. bad_ground, pick worse")
do
  danger.panic_scores = function() return false, 20.0, "test" end
  -- 89895: here pill_at 166 (bad ground), pick (124,123) pill_at 218.
  HERE = terms(TMX, TMY, 3.00, 166, 0.25)
  local r = run(terms(124, 123, 3.00, 218, 0.25))
  check("knob on: rejected", r._reject == "no_gain", r._reject)
  C.TAKE_COVER_NEED_SAFER_PICK = false
  r = run(terms(124, 123, 3.00, 218, 0.25))
  check("knob off: old bad_ground bid 60 - margin > 60", r.cost > 60 and r.cost < 1e8, r.cost)
  C.TAKE_COVER_NEED_SAFER_PICK = true
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
