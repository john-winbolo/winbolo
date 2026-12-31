-- =========================================================================
-- test_refuel_shielded_price.lua -- standalone unit tests (2026-12-12) for
-- C.REFUEL_SHIELDED_PRICE (constants.lua, goals.lua M.refuel_shield_price,
-- builder.lua M.bsv2_pick / M.bsv2_pad_threats, base_shield_v2.lua
-- M.pill_angry_skip).
--
-- Andrew: "REFUEL_SHIELDED_PRICE sounds good, but it should only count if
-- the pill anger is low enough that it's a valid move ... for now, let's
-- just treat bases with 2 or more pills in range how it is now".
-- Debug session 20261212_113145_1_g13_oil_helmloss_part7of21 bot0: own
-- base #3 (130,137), 48 shells, pill #8 at 7.1 tiles covers the whole pad;
-- priced ~9,300-10,500 though the base shield could wall #8 off.
--
-- Base #1 at (140,121). Pill #14 at (140,126), 5 tiles south: shoots the
-- pad with an open line. The shield plan (BSV2.plan) and the engine shell
-- walk are stubbed; the rule's own logic is real.
--
-- Run from this directory with the LuaJIT built beside the game:
--   /d/Development/winbolo-combined/build/_deps/luajit_src-src/src/luajit.exe test_refuel_shielded_price.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, ...)
    local t = {}
    for i = 1, select("#", ...) do t[#t + 1] = tostring((select(i, ...))) end
    LOG[#LOG + 1] = table.concat(t)
  end })

_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.cpf_cost_to = _G.cpf_cost_to or function() return 1e30 end
_G.cpf_set_config = _G.cpf_set_config or function() end
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
local WALLS = {}
_G.get_terrain = function(x, y) return WALLS[y * 256 + x] or 7 end
-- BSV2.exact_sim reads this global.
_G.cpf_simulate_shot_with_tanks = function() return nil end

local C = require("constants")
local G = require("goals")
local B = require("builder")
local BSV2 = require("base_shield_v2")
local threat = require("threat")
local cpf = require("cpathfinder")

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

local BMX, BMY = 140, 121
local TMX, TMY = 146, 121
local function mkworld(extra_pills)
  local w = { tanks = {}, pills = {}, bases = {
    [1] = { mx = BMX, my = BMY, owner = "friendly", health = 90 },
  } }
  w.pills[14] = { mx = 140, my = 126, owner = "hostile", health = 8, anger = 0 }
  for id, q in pairs(extra_pills or {}) do w.pills[id] = q end
  return w
end
local function mkinfo(man)
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128,
    man_status = man or C.LGM_IN_TANK or 0, trees = 10, shells = 12, mines = 0,
    armour = 40, player_number = 0 }
end

-- Stub plan: pills in PLAN get one wall at (140,122), walk 40 gt; FREE
-- pills: no shell reaches the pad; others: no plan.
local PLAN, FREE, FOREST = {}, {}, false
BSV2.plan = function(state, world, pill, bmx, bmy, others)
  local k = pill.my * 256 + pill.mx
  if FREE[k] then return {}, { free = true } end
  if PLAN[k] then
    return { { mx = 140, my = 122 } }, { v2 = true, walk = 40, forest = FOREST or nil }
  end
  return nil
end
local ANGRY = false
local real_angry = BSV2.pill_angry_skip
BSV2.pill_angry_skip = function(...)
  if ANGRY then return true, 6, "model", 6, "model", 100 end
  return false, 100, "model"
end

-- Threat stamps at the pad: pill #14 gives 300, another pill 50, tanks 7.
local TK = BMY * 256 + BMX
threat.pill_contrib = { [126 * 256 + 140] = { [TK] = 300 } }
threat.tank_grid = { [TK] = 7 }

local function price(world, info, obj)
  local state = { tick = 50000 }
  return G.refuel_shield_price(state, world, info or mkinfo(), obj or world.bases[1], TMX, TMY, 50000)
end
local function reset()
  PLAN, FREE, FOREST, ANGRY = { [126 * 256 + 140] = true }, {}, false, false
  for k in pairs(WALLS) do WALLS[k] = nil end
end

print("knobs")
check("REFUEL_SHIELDED_PRICE default true", C.REFUEL_SHIELDED_PRICE == true)
check("mast preset false", C.PRESETS.mast.REFUEL_SHIELDED_PRICE == false)
check("keel preset false", C.PRESETS.keel.REFUEL_SHIELDED_PRICE == false)

print("one calm pill, shield plan for it")
reset()
local ok, r = price(mkworld())
check("priced", ok == true, ok)
check("pill danger off, tank layer kept", ok and r.rest == 7, ok and r.rest)
local want = (2 * 40 + C.BSV2_ONSQUARE_GT) / C.REPAIR_DEAD_GRASS_TICKS_PER_TILE
check("cost = (2 x walk + on-square) / grass gt per tile", ok and math.abs(r.cost - want) < 1e-9, ok and r.cost)
check("chip", ok and r.chip:find("shieldprice{pill#14 anger 0.00 iv 100 walls 1 trip 115gt", 1, true), ok and r.chip)

print("forest wall: harvest time added")
reset(); FOREST = true
ok, r = price(mkworld())
check("forest cost", ok and math.abs(r.cost - (2 * 40 + C.BSV2_ONSQUARE_GT + C.BSV2_HARVEST_GT) / 16) < 1e-9, ok and r.cost)

print("other pill stamps stay")
reset()
threat.pill_contrib[130 * 256 + 150] = { [TK] = 50 }
ok, r = price(mkworld())
check("rest = other pill + tanks", ok and r.rest == 57, ok and r.rest)
threat.pill_contrib[130 * 256 + 150] = nil

print("knob off / no pill shoots the pad: no chip")
reset()
C.REFUEL_SHIELDED_PRICE = false
ok, r = price(mkworld())
check("knob off: nil", ok == nil and r == nil, ok)
C.REFUEL_SHIELDED_PRICE = true
local w = mkworld(); w.pills[14].my = 135   -- 14 tiles away
ok, r = price(w)
check("no reach: nil", ok == nil, ok)

print("2 open-line pills: old price")
reset()
PLAN[126 * 256 + 136] = true
ok, r = price(mkworld({ [15] = { mx = 136, my = 126, owner = "neutral", health = 5 } }))
check("skip", ok == false and r:find("2 pills with open lines", 1, true), r)

print("second pill behind a standing wall: counts as one")
reset()
WALLS[124 * 256 + 137] = C.T_BUILDING
WALLS[123 * 256 + 138] = C.T_BUILDING
ok, r = price(mkworld({ [15] = { mx = 136, my = 126, owner = "neutral", health = 5 } }))
check("priced", ok == true, r)

print("anger too high: old price")
reset(); ANGRY = true
ok, r = price(mkworld())
check("skip angry", ok == false and r:find("too angry", 1, true), r)

print("shield arm would pick another pill first")
reset()
-- pill #15 at (142,119): nearer, has a plan, but a wall in its line.
WALLS[120 * 256 + 141] = C.T_BUILDING
PLAN[119 * 256 + 142] = true
ok, r = price(mkworld({ [15] = { mx = 142, my = 119, owner = "hostile", health = 8 } }))
check("skip other pick", ok == false and r:find("shield picks pill at (142,119) first", 1, true), r)

print("no plan for the pill")
reset(); PLAN = {}
ok, r = price(mkworld())
check("skip no plan", ok == false and r:find("no wall plan", 1, true), r)
reset(); PLAN = {}; FREE[126 * 256 + 140] = true
ok, r = price(mkworld())
check("skip free", ok == false and r:find("no shell reaches the pad", 1, true), r)

print("unshieldable: builder dead")
reset()
ok, r = price(mkworld(), mkinfo(C.LGM_DEAD))
check("skip builder dead", ok == false and r:find("builder_dead", 1, true), r)

print("not our base")
reset()
local w2 = mkworld(); w2.bases[1].owner = "neutral"
ok, r = price(w2)
check("skip neutral", ok == false and r:find("not our base", 1, true), r)

print("needed knobs")
for _, k in ipairs({ "REFUEL_REJECT_UNSHIELDABLE", "BASE_SHIELD_ANY_GOAL",
                     "BASE_SHIELD_V2_PLAN", "BASE_SHIELD_V2_STAY" }) do
  reset()
  local old = C[k]; C[k] = false
  ok, r = price(mkworld())
  C[k] = old
  check("needs " .. k, ok == false and r:find("needs " .. k, 1, true), r)
end

print("bsv2_pick: nearest pill with a plan, free ones passed over")
reset()
PLAN = { [1 * 256 + 1] = true, [2 * 256 + 2] = true }
FREE = { [3 * 256 + 3] = true }
local th = {
  { pill = { mx = 2, my = 2 }, dist = 5 },
  { pill = { mx = 3, my = 3 }, dist = 2 },
  { pill = { mx = 1, my = 1 }, dist = 5 },
  { pill = { mx = 4, my = 4 }, dist = 1 },
}
local pp, pd, pw, pk, none = B.bsv2_pick({}, {}, th, 0, 0)
check("pick (1,1) (tie on dist, lower key)", pp == th[3].pill, pp and (pp.mx .. "," .. pp.my))
check("walls returned", pw and #pw == 1, pw)
check("found: no none", none == nil, none)
PLAN = {}
pp, pd, pw, pk, none = B.bsv2_pick({}, {}, th, 0, 0)
check("no plan: nil + none = first no-plan pill", pp == nil and none and none.pill == th[4].pill, pp)

print("bsv2_pad_threats: perception rows for the pad")
local w3 = mkworld({ [15] = { mx = 140, my = 140, owner = "hostile", health = 8 },
                     [16] = { mx = 141, my = 121, owner = "friendly", health = 8 },
                     [17] = { mx = 139, my = 121, owner = "neutral", health = 0 } })
local rows = B.bsv2_pad_threats(w3, BMX, BMY)
check("one row (#14)", #rows == 1 and rows[1].id == 14, #rows)

print("pill_angry_skip (real): calm now / calm by arrival / angry")
BSV2.pill_angry_skip = real_angry
local real_est, real_sus, real_plan = BSV2.est_interval, BSV2.sustainable, BSV2.plan
local IV = { now = 100, later = 100 }
BSV2.est_interval = function(state, p, T) return (T > 50000) and IV.later or IV.now, "model" end
BSV2.sustainable = function(I) return I >= 45 end
local OUT = false
BSV2.plan = function() return {}, { out = OUT or nil } end
local real_travel = cpf.estimate_tank_travel_ticks
cpf.estimate_tank_travel_ticks = function() return 200 end
local ctx = { x = { pill_range = 2048 }, need = 300 }
local a = BSV2.pill_angry_skip({}, {}, mkinfo(), BMX, BMY, { mx = 140, my = 126 }, TMX, TMY, 50000, ctx)
check("calm now: not angry", a == false, a)
IV.now, IV.later = 6, 100
ctx = { x = { pill_range = 2048 }, need = 300 }
local a2, _, _, Ia, _, arr = BSV2.pill_angry_skip({}, {}, mkinfo(), BMX, BMY, { mx = 140, my = 126 }, TMX, TMY, 50000, ctx)
check("calm by arrival: not angry", a2 == false and Ia == 100 and arr == 200, a2)
IV.now, IV.later = 6, 6
ctx = { x = { pill_range = 2048 }, need = 300 }
local a3 = BSV2.pill_angry_skip({}, {}, mkinfo(), BMX, BMY, { mx = 140, my = 126 }, TMX, TMY, 50000, ctx)
check("angry at arrival: angry", a3 == true, a3)
OUT = true
ctx = { x = { pill_range = 2048 }, need = 300 }
local a4 = BSV2.pill_angry_skip({}, {}, mkinfo(), BMX, BMY, { mx = 140, my = 126 }, TMX, TMY, 50000, ctx)
check("angry but park point needs no wall: not angry", a4 == false, a4)
BSV2.est_interval, BSV2.sustainable, BSV2.plan = real_est, real_sus, real_plan
cpf.estimate_tank_travel_ticks = real_travel

print("refuel_fire_fallback.shield_priced_pill: route check uses the same price")
local RFF = require("refuel_fire_fallback")
local real_sp = G.refuel_shield_price
local SPP = { mx = 140, my = 126 }
local SP_OK = true
G.refuel_shield_price = function(state, world, info, obj)
  if SP_OK and obj.mx == BMX and obj.my == BMY then return true, { pill = SPP, rest = 0, cost = 4, chip = "" } end
  return SP_OK and nil or false, " shieldprice_skip{x}"
end
local wb = { bases = { [3] = { mx = BMX, my = BMY, owner = "friendly" } }, pills = {} }
local got = RFF.shield_priced_pill({}, wb, mkinfo(), { target_id = 3, mx = BMX, my = BMY }, TMX, TMY, 100)
check("priced base: its pill is returned", got == SPP, got)
got = RFF.shield_priced_pill({}, wb, mkinfo(), { target_id = 9, mx = BMX, my = BMY }, TMX, TMY, 100)
check("wrong target_id: base found by square", got == SPP, got)
SP_OK = false
got = RFF.shield_priced_pill({}, wb, mkinfo(), { target_id = 3, mx = BMX, my = BMY }, TMX, TMY, 100)
check("skip: nil", got == nil, got)
SP_OK = true
C.REFUEL_SHIELDED_PRICE = false
got = RFF.shield_priced_pill({}, wb, mkinfo(), { target_id = 3, mx = BMX, my = BMY }, TMX, TMY, 100)
check("knob off: nil", got == nil, got)
C.REFUEL_SHIELDED_PRICE = true
G.refuel_shield_price = real_sp

print(string.format("%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
