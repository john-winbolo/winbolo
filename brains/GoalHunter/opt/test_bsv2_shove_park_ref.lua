-- =========================================================================
-- test_bsv2_shove_park_ref.lua -- standalone unit tests (2026-12-11) for
-- C.BSV2_SHOVE_PARK_REF (base_shield_v2.lua M.front_ref, M.shield_left
-- ref, M.repair_due, M.farm_ok, M.verdict; builder.lua
-- base_shield_sustain_decide's harvest). Arena ex13_harvest_off: an ally's
-- shell shoved the tank off the covered park point (t=2715), the ray from
-- the pill to the tank missed the wall, left read 0 and the harvest went
-- out with no gap check (t=2716); the wall fell with the builder away.
--   1. knob: on by default, off in KEEL, every keel_* preset and MAST.
--   2. shield_left: shoved -> exposed by the tank ray; the park point's
--      wall with ref (knob on); no park point -> the standing plan wall.
--   3. farm_ok while shoved: refused (repair due at the next landing).
--   4. the builder's harvest: on -> hold farm why=gap; off -> farm (bug).
--   5. verdict while shoved: the front-wall branch (on), exposed (off).
-- Run from this directory with the LuaJIT built beside the game:
--   D:/Development/winbolo-combined/build/_deps/luajit_src-src/src/luajit.exe test_bsv2_shove_park_ref.lua
-- The stub setup is a copy of test_bsv2_repair_one_left.lua's.
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })

_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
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
_G.cpf_estimate_tank_travel_ticks = function() return 50 end

local GRASS = 7
local TER = {}
_G.get_terrain = function(mx, my) return TER[my * 256 + mx] or GRASS end
_G.cpf_lgm_walk_path = function(sx, sy, dx, dy, bx, by, maxt, stuck, out)
  local x, y = sx * 256 + 128, sy * 256 + 128
  local tx, ty = dx * 256 + 128, dy * 256 + 128
  local n = 0
  while (x ~= tx or y ~= ty) and n < maxt do
    if x ~= tx then x = x + (tx > x and 16 or -16)
    else y = y + (ty > y and 16 or -16) end
    n = n + 1
    out[n * 2 - 1], out[n * 2] = x, y
  end
  return n
end
_G.cpf_lgm_travel_ticks_map = function(sx, sy, dx, dy)
  return (math.abs(sx - dx) + math.abs(sy - dy)) * 16
end

-- Engine pill-shell walk (classic rules: shell_speed 32, shell_start_add 5,
-- shell_life 8, pill_fire_length 8.375, tank_hit_radius 112). utilCalcAngle
-- aim, utilCalcDistance start offset, 24.8 step, tank circle before the
-- square on each step (brain_pathfinder.c simulate_shot_walk_tanks).
local R2PI = 2.0 * 3.14159
local function rnd(v) if v >= 0 then return math.floor(v + 0.5) else return -math.floor(-v + 0.5) end end
local function calc_angle(x1, y1, x2, y2)
  local gx, gy = math.abs(x2 - x1), math.abs(y2 - y1)
  local a = (gy ~= 0) and math.atan(gx / gy) or math.pi / 2
  local r = (256.0 / 360.0) * ((a / R2PI) * 360.0)
  if x2 - x1 <= 0 and y2 - y1 <= 0 then r = 256.0 - r
  elseif x2 - x1 > 0 and y2 - y1 >= 0 then r = 128.0 - r
  elseif x2 - x1 <= 0 and y2 - y1 >= 0 then r = r + 128.0 end
  return r
end
local SIM_CALLS = 0
_G.cpf_simulate_shot_with_tanks = function(ox, oy, tx, ty, shooter, sight, tanks, owner)
  SIM_CALLS = SIM_CALLS + 1
  local ang = calc_angle(ox, oy, tx, ty) - 64
  if ang < 0 then ang = ang + 256.0 end
  local d = ((360.0 / 256.0) * ang / 360.0) * R2PI
  local x = ox + 5 * rnd(32 * math.cos(d))
  local y = oy + 5 * rnd(32 * math.sin(d))
  local xs, ys = rnd(32 * math.cos(d) * 256.0), rnd(32 * math.sin(d) * 256.0)
  local xa, ya = 0, 0
  local out = { { mx = math.floor(ox / 256), my = math.floor(oy / 256), hit_type = 0, hit_id = 0 } }
  local lx, ly = out[1].mx, out[1].my
  local mx, my = math.floor(x / 256), math.floor(y / 256)
  if mx ~= lx or my ~= ly then
    out[#out + 1] = { mx = mx, my = my, hit_type = 0, hit_id = 0 }; lx, ly = mx, my
  end
  for _ = 1, 1 + math.floor(8 * 8.375) - 5 do
    xa, ya = xa + xs, ya + ys
    local xm, ym = math.floor(xa / 256), math.floor(ya / 256)
    xa, ya = xa - xm * 256, ya - ym * 256
    x, y = x + xm, y + ym
    for i = 1, #tanks do
      local t = tanks[i]
      if t.player_num ~= owner then
        local dx, dy = t.wx - x, t.wy - y
        if math.abs(dx) < 112 and math.abs(dy) < 112 and dx * dx + dy * dy < 112 * 112 then
          out[#out + 1] = { mx = math.floor(x / 256), my = math.floor(y / 256), hit_type = 1, hit_id = t.player_num }
          return out
        end
      end
    end
    mx, my = math.floor(x / 256), math.floor(y / 256)
    if mx ~= lx or my ~= ly then
      out[#out + 1] = { mx = mx, my = my, hit_type = 0, hit_id = 0 }; lx, ly = mx, my
    end
  end
  return out
end


local C      = require("constants")
local cpf    = require("cpathfinder")
local danger = require("danger")
local B      = require("builder")
local V2     = require("base_shield_v2")
local U      = require("util")
local QR     = require("quick_repair")
local PS     = require("pt2_start")
local KLK    = require("pt2_kill_lock")
require("pill_cover").pill_on_square = function() return nil end
cpf.influence_at = function() return 1 end
danger.tank_fire_age = function() return nil, nil end

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print(string.format("  ok   %s", name))
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end
local function log_has(pat)
  for i = #LOG, 1, -1 do if LOG[i]:find(pat, 1, true) then return LOG[i] end end
  return nil
end
local X = { pill_range = 2048, pill_attack_ticks = 100, pill_attack_min_ticks = 6,
            pill_angry_divisor = 2, pill_cooldown_ticks = 32, lgm_build_ticks = 20,
            shell_damage = 5, tank_full_armour = 40, tank_full_shells = 40 }
-- Arena ex13 / ex12 layout: pad (102,131), shield pill (101,132) south-west,
-- the plan's wall (101,131) west of the pad, park point (102.32,131.32).
local TX, TY = 102, 131
local PMX, PMY = 101, 132
local NOW = 2716
local function reset()
  for k in pairs(TER) do TER[k] = nil end
  for i = #LOG, 1, -1 do LOG[i] = nil end
  C.SHOT_SIM_ENGINE_EXACT = true
  C.BASE_SHIELD_V2_PLAN, C.BASE_SHIELD_V2_SCHED, C.BASE_SHIELD_V2_STAY = true, true, true
end
-- one loop record: pad, pill, the plan's wall, the park point; the tank on
-- the park point, the pill firing every `iv` with its last fire `ago` ago.
local function mk(opts)
  opts = opts or {}
  local pill = { mx = PMX, my = PMY, anger = 0, anger_tick = 1000, owner = "hostile", health = 15 }
  local state = { tick = NOW, perc = { enemy_tanks = {}, pill_threats = { { pill = pill, id = 15, dist = 1 } } },
                  builder = { mode = "opportunistic" } }
  local world = { pills = { [15] = pill }, bases = {}, pill_at = {}, base_at = {} }
  local walls, pk = V2.plan(state, world, pill, TX, TY)
  local info = { tankx = pk.wx, tanky = pk.wy, man_status = C.LGM_INTANK, trees = opts.trees or 9,
                 armour = opts.armour or 31, shells = opts.shells or 40, objects = {},
                 base = { x = TX, y = TY }, player_number = 0 }
  local S = { bmx = TX, bmy = TY, pill = pill, park = pk, walls = {}, set = {}, built = {} }
  for _, w in ipairs(pk.wsq) do
    S.walls[#S.walls + 1] = { mx = w.mx, my = w.my }
    S.set[w.my * 256 + w.mx] = true
  end
  local iv, ago = opts.iv or 47, opts.ago or 25
  S.v2 = { land = {}, farm_trips = 0, iv = iv, f0 = NOW - ago - iv, f1 = NOW - ago, t0 = NOW - 500 }
  state._bss = S
  return state, world, info, S, pk, walls
end
local WX, WY = 101, 131
local WK = WY * 256 + WX
-- The shoved place of ex13_harvest_off (brainrec engine 5452): an ally's
-- shell pushed the tank 0.45 squares south off the park point.
local SHOVE_X, SHOVE_Y = math.floor(102.44 * 256), math.floor(131.89 * 256)

reset()
local K0 = C.BSV2_SHOVE_PARK_REF
print("1. knob")
check("default on", C.BSV2_SHOVE_PARK_REF == true)
check("KEEL off", C.PRESETS.keel.BSV2_SHOVE_PARK_REF == false)
check("MAST off", C.PRESETS.mast.BSV2_SHOVE_PARK_REF == false)
for name, p in pairs(C.PRESETS) do
  if type(p) == "table" and name:match("^keel") then
    check("preset " .. name .. " off", p.BSV2_SHOVE_PARK_REF == false, p.BSV2_SHOVE_PARK_REF)
  end
end

print("2. shield_left / front_ref: shoved off the park point")
do
  reset()
  local st, world, info, S = mk()
  TER[WK] = C.T_HALFBUILD
  V2.hits_tab(st)[WK] = 3
  local l0, k0 = V2.shield_left(st, S, info)
  check("on the park point: the wall is in front, 2 hits left", k0 == WK and l0 == 2, tostring(l0) .. "/" .. tostring(k0))
  info.tankx, info.tanky = SHOVE_X, SHOVE_Y
  local l1, k1 = V2.shield_left(st, S, info)
  check("shoved, ray to the tank: exposed (left 0)", l1 == 0 and k1 == nil, l1)
  C.BSV2_SHOVE_PARK_REF = true
  local l2, k2 = V2.shield_left(st, S, info, true)
  check("shoved, ref (knob on): the park point's wall", k2 == WK and l2 == 2, tostring(l2) .. "/" .. tostring(k2))
  C.BSV2_SHOVE_PARK_REF = false
  local l3, k3 = V2.shield_left(st, S, info, true)
  check("shoved, ref (knob off): exposed (old)", l3 == 0 and k3 == nil, l3)
  C.BSV2_SHOVE_PARK_REF = true
  -- no park point: the standing plan wall with the fewest hits left
  S.park = nil
  local l4, k4 = V2.shield_left(st, S, info, true)
  check("no park point: the standing plan wall", k4 == WK and l4 == 2, tostring(l4) .. "/" .. tostring(k4))
  TER[WK] = C.T_GRASS
  local l5, k5 = V2.shield_left(st, S, info, true)
  check("no wall standing: exposed", l5 == 0 and k5 == nil, l5)
end

print("3. farm_ok while shoved: the gap check runs")
do
  reset()
  local st, world, info, S = mk({ iv = 47, ago = 25 })
  TER[WK] = C.T_HALFBUILD
  V2.hits_tab(st)[WK] = 3
  S.v2.land[WK] = NOW - 25 + 8            -- the last pill shell landed on the wall
  info.tankx, info.tanky = SHOVE_X, SHOVE_Y
  local fc = { mx = 104, my = 135, d = 4 }
  C.BSV2_SHOVE_PARK_REF = true
  local ok, why = V2.farm_ok(st, S, info, fc, NOW, X)
  check("on: refused, the repair is due before the trip ends", ok == false and tostring(why):find("^gap"), why)
  local due, R, n = V2.repair_due(st, S, info, NOW, X)
  check("on: repair due at the next landing (hit 4)", due == NOW - 25 + 8 + 47 and R == 4 and n == 3,
        tostring(due) .. " R=" .. tostring(R) .. " n=" .. tostring(n))
  C.BSV2_SHOVE_PARK_REF = false
  local ok2 = V2.farm_ok(st, S, info, fc, NOW, X)
  check("off: no front wall, no timing: ok (old)", ok2 == true, ok2)
  C.BSV2_SHOVE_PARK_REF = true
end

print("4. builder harvest decision while shoved (ex13_harvest_off t=2716)")
do
  reset()
  local st, world, info, S = mk({ iv = 47, ago = 25 })
  TER[WK] = C.T_HALFBUILD
  V2.hits_tab(st)[WK] = 3
  S.v2.land[WK] = NOW - 25 + 8
  info.tankx, info.tanky = SHOVE_X, SHOVE_Y
  local b = st.builder
  b.mode = "base_shield"
  local function run()
    b.bss = { act = "farm", need = 12, v2 = true }
    S.v2.gap_farms = 0
    local pick0 = B.bss_pick_forest
    B.bss_pick_forest = function() return { mx = 104, my = 135, d = 4 }, { forests = 4, line = 0, far = 0, tried = 1 } end
    local cmd = B.base_shield_sustain_decide(st, world, info, NOW, function() return false end)
    B.bss_pick_forest = pick0
    return cmd
  end
  C.BSV2_SHOVE_PARK_REF = true
  local cmd = run()
  check("on: no farm order", cmd == nil, cmd and cmd.action)
  if HAS_PRINT2 then
    check("on: hold farm why=gap logged", log_has("hold pad=(102,131) farm why=gap") ~= nil, LOG[#LOG])
  end
  C.BSV2_SHOVE_PARK_REF = false
  local cmd2 = run()
  check("off: the farm goes out with no gap check (the bug)", cmd2 and cmd2.action == BUILDMODE_FARM, cmd2)
  C.BSV2_SHOVE_PARK_REF = true
end

print("5. verdict while shoved: the front-wall branch, not the exposed one")
do
  reset()
  local st, world, info, S = mk({ iv = 30, ago = 5, armour = 31 })
  TER[WK] = C.T_HALFBUILD
  V2.hits_tab(st)[WK] = 4                 -- 1 hit left
  info.tankx, info.tanky = SHOVE_X, SHOVE_Y
  local x2 = { pill_range = 2048, pill_attack_ticks = 100, pill_attack_min_ticks = 6, pill_angry_divisor = 2,
               pill_cooldown_ticks = 32, lgm_build_ticks = 20, shell_damage = 5, tank_full_armour = 40,
               tank_full_shells = 40 }
  local ex0 = C.BSV2_EXPOSED_REBUILD_FIT
  C.BSV2_EXPOSED_REBUILD_FIT = false
  C.BSV2_SHOVE_PARK_REF = true
  local why = V2.verdict(st, world, info, S, nil, NOW, x2)
  check("on: iv 30 < 40, 1 hit left, refuel not covered: last_hit", why and why:find("^last_hit"), why)
  C.BSV2_SHOVE_PARK_REF = false
  local why2 = V2.verdict(st, world, info, S, nil, NOW, x2)
  check("off: exposed branch, a plan wall planned: stay (old)", why2 == nil, why2)
  C.BSV2_SHOVE_PARK_REF = true
  C.BSV2_EXPOSED_REBUILD_FIT = ex0
end

C.BSV2_SHOVE_PARK_REF = K0
print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
