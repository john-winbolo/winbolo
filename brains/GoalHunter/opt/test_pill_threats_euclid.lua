-- =========================================================================
-- test_pill_threats_euclid.lua -- standalone unit tests (2026-12-11) for
-- C.PILL_THREATS_EUCLID: perception's pill_threats list (and
-- nearest_hostile_pill) use straight-line distance for the PILL_RANGE_MAP
-- (9) test and the stored dist.
-- Case g08: pad (143,115), MAST pill #1 at (138,110), offset (5,5):
-- straight 7.07 (inside the pill's fire range 8), Manhattan 10. With
-- Manhattan the pill was left out of pill_threats, base_shield_pick (which
-- reads only that list) planned no wall, and the carrier died on the pad.
--   1. knobs and presets.
--   2. perception.update, (5,5) pill: in the list with the knob on (dist
--      7.07), out with it off (the old rule).
--   3. (7,7) pill (9.9): out both ways.
--   4. nearest_hostile_pill dist follows the knob.
--   5. base_shield_pick on the g08 geometry: the pill with the knob on,
--      nothing with it off. (No engine shot sim here, so the pick runs its
--      pre-v2 rules; the v2 plan reads the same list.)
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_pill_threats_euclid.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end },
  { __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })
_G.print2 = function(s) LOG[#LOG + 1] = tostring(s) end

if not math.atan2 then math.atan2 = function(y, x) return math.atan(y, x) end end
if math.atan2 then
  local _a1, _a2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _a1(y) else return _a2(y, x) end end
end

_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE, _G.OBJECT_NEUTRAL = 1, 2
_G.BUILDMODE_FARM, _G.BUILDMODE_ROAD, _G.BUILDMODE_BUILD = 1, 2, 3
_G.BUILDMODE_PBOX, _G.BUILDMODE_MINE = 4, 5
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.KIND_NORMAL = 0
_G.get_terrain = function() return 7 end   -- grass everywhere
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
-- Every engine pathfinder call (cpf_*) is a no-op that answers nil.
setmetatable(_G, { __index = function(_, k)
  if type(k) == "string" and k:match("^cpf_") then
    return function() return nil end
  end
end })

local C      = require("constants")
local U      = require("util")
local danger = require("danger")
local threat = require("threat")
local PP     = require("pill_portfolio")
local AS     = require("ally_state")
local PERC   = require("perception")
local B      = require("builder")

U.ttype = function() return C.T_GRASS end
danger.update_fire_clock      = function() end
danger.tank_fire_age          = function() return nil end
danger.lgm_shell_gate         = function() return nil end
danger.lgm_certain_death      = function() return nil end
danger.log_certain_death      = function() end
danger.lgm_path_safe_enhanced = function() return true end
danger.danger_at              = function() return 0 end
threat.at          = function() return 0 end
PP.on_front_line   = function() return false end
AS.init()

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

-- ── 1. knobs ─────────────────────────────────────────────────────────────
print("1. knobs")
check("PILL_THREATS_EUCLID default true", C.PILL_THREATS_EUCLID == true, C.PILL_THREATS_EUCLID)
check("keel false", C.PRESETS.keel.PILL_THREATS_EUCLID == false, C.PRESETS.keel.PILL_THREATS_EUCLID)
check("mast false", C.PRESETS.mast.PILL_THREATS_EUCLID == false, C.PRESETS.mast.PILL_THREATS_EUCLID)
local KNOB0 = C.PILL_THREATS_EUCLID

-- ── Fixture: g08, tank on the pad (143,115) ──────────────────────────────
local PADX, PADY = 143, 115
local function mk_world(px, py)
  local pills = { [1] = { mx = px, my = py, health = 15, owner = "hostile", anger = 0 } }
  local world = { pills = pills, pill_at = {}, bases = {}, base_at = {} }
  for id, p in pairs(pills) do
    world.pill_at[p.my * 256 + p.mx] = { { pill = p, id = id } }
  end
  return world
end
local function mk_state()
  return { player_number = 1, tick = 1000, builder = { mode = "suppressed" },
           goal = { kind = "refuel_at_base", mx = PADX, my = PADY } }
end
local function mk_info()
  return { tankx = PADX * 256 + 128, tanky = PADY * 256 + 128,
           trees = 4, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, carried_pills = 0, player_number = 1, shells = 27,
           reload = false, reload_ticks = 13, objects = {} }
end
local function perceive(knob, px, py)
  C.PILL_THREATS_EUCLID = knob
  local st, w = mk_state(), mk_world(px, py)
  local ok, err = pcall(PERC.update, st, w, mk_info())
  C.PILL_THREATS_EUCLID = KNOB0
  if not ok then return nil, err end
  return st, w
end
local function near(a, b) return a and math.abs(a - b) < 1e-6 end

-- ── 2. (5,5) diagonal pill ───────────────────────────────────────────────
print("2. (5,5) pill (138,110): straight 7.07, Manhattan 10")
do
  local st, err = perceive(true, 138, 110)
  check("knob on: perception.update ran", st ~= nil, err)
  local pt = st and st.perc.pill_threats or {}
  check("knob on: in pill_threats", #pt == 1, #pt)
  check("knob on: dist is 7.07", pt[1] and near(pt[1].dist, math.sqrt(50)), pt[1] and pt[1].dist)
  st, err = perceive(false, 138, 110)
  check("knob off: perception.update ran", st ~= nil, err)
  pt = st and st.perc.pill_threats or {}
  check("knob off: not in pill_threats (old rule)", #pt == 0, #pt)
end

-- ── 3. (7,7) diagonal pill ───────────────────────────────────────────────
print("3. (7,7) pill (136,108): straight 9.9, Manhattan 14")
for _, knob in ipairs({ true, false }) do
  local st, err = perceive(knob, 136, 108)
  local pt = st and st.perc.pill_threats or {}
  check(string.format("knob %s: not in pill_threats", tostring(knob)), st and #pt == 0, err or #pt)
end

-- ── 4. nearest_hostile_pill ──────────────────────────────────────────────
print("4. nearest_hostile_pill dist follows the knob")
do
  local st = perceive(true, 136, 108)
  local n = st and st.perc.nearest_hostile_pill
  check("knob on: dist 9.9 (straight)", n and near(n.dist, math.sqrt(98)), n and n.dist)
  st = perceive(false, 136, 108)
  n = st and st.perc.nearest_hostile_pill
  check("knob off: dist 14 (Manhattan)", n and n.dist == 14, n and n.dist)
end

-- ── 5. base_shield_pick on the g08 geometry ──────────────────────────────
print("5. base_shield_pick, pad (143,115), pill (138,110)")
do
  local st, w = perceive(true, 138, 110)
  local p, d, wx, wy = B.base_shield_pick(st, PADX, PADY, w)
  check("knob on: picks the pill", p and p.mx == 138 and p.my == 110,
        p and string.format("(%d,%d)", p.mx, p.my))
  check("knob on: dist 7.07", near(d, math.sqrt(50)), d)
  check("knob on: a wall square next to the pad",
        wx and math.abs(wx - PADX) <= 1 and math.abs(wy - PADY) <= 1,
        tostring(wx) .. "," .. tostring(wy))
  st, w = perceive(false, 138, 110)
  p = B.base_shield_pick(st, PADX, PADY, w)
  check("knob off: no pick (old rule, the g08 death)", p == nil, p)
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
