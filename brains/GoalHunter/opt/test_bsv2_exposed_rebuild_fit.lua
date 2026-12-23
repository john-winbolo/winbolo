-- =========================================================================
-- test_bsv2_exposed_rebuild_fit.lua -- standalone unit tests (2026-12-11)
-- for C.BSV2_EXPOSED_REBUILD_FIT (base_shield_v2.lua M.rebuild_fits and
-- M.verdict's exposed branch). Arena ex12_iv42: the wall fell, the pill
-- fired every 42 gt, the builder's walk (15) plus the time on the square
-- (35) could not fit in the gap, yet the plan kept the tank on the bare pad.
--   1. knob: on by default, off in KEEL, every keel_* preset and MAST.
--   2. rebuild_fits: walk, interval, lag, forest, no square, not firing.
--   3. verdict exposed: no fit at iv 42 -> leave by the unshielded rule;
--      a fit -> stay; knob off -> stay (old); a slow pill -> stay.
--   4. PAD_LEAVE_SURVIVE_TURN does not hold an exposed tank (no deadlock).
-- Run from this directory with the LuaJIT built beside the game:
--   D:/Development/winbolo-combined/build/_deps/luajit_src-src/src/luajit.exe test_bsv2_exposed_rebuild_fit.lua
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

local K0 = C.BSV2_EXPOSED_REBUILD_FIT
print("1. knob")
check("default on", C.BSV2_EXPOSED_REBUILD_FIT == true)
check("KEEL off", C.PRESETS.keel.BSV2_EXPOSED_REBUILD_FIT == false)
check("MAST off", C.PRESETS.mast.BSV2_EXPOSED_REBUILD_FIT == false)
for name, p in pairs(C.PRESETS) do
  if type(p) == "table" and name:match("^keel") then
    check("preset " .. name .. " off", p.BSV2_EXPOSED_REBUILD_FIT == false, p.BSV2_EXPOSED_REBUILD_FIT)
  end
end

-- The builder's walk from the tank to the wall square (gt): the map's
-- travel sim stub.
local WALK = 15
_G.cpf_lgm_travel_ticks_map = function() return WALK end

print("2. rebuild_fits")
do
  reset()
  local st, world, info, S = mk({ iv = 42, ago = 5 })
  TER[WK] = C.T_GRASS                      -- the wall is gone: exposed
  local min_iv = V2.repair_min_iv(info)
  check("repair_min_iv 40 (lag 0)", min_iv == 40, min_iv)
  WALK = 15
  local ok, why = V2.rebuild_fits(st, world, info, S, 42, NOW)
  check("iv 42, walk 15: 15+35 > 41: no fit", ok == false and why == "walk=15+35>42-1 wall=(101,131)", why)
  WALK = 6
  check("iv 42, walk 6: 6+35 <= 41: fits", V2.rebuild_fits(st, world, info, S, 42, NOW) == true)
  WALK = 15
  local ok2, why2 = V2.rebuild_fits(st, world, info, S, 30, NOW)
  check("iv 30 < 40: no fit", ok2 == false and why2 == "iv=30<40 lag=0", why2)
  info.ping_ms = 90
  local ok3, why3 = V2.rebuild_fits(st, world, info, S, 42, NOW)
  check("iv 42 with lag 5 (ping 90): 42 < 45: no fit", ok3 == false and why3 == "iv=42<45 lag=5", why3)
  info.ping_ms = nil
  TER[WK] = C.T_FOREST
  check("forest on the wall square: fits (clear it)", V2.rebuild_fits(st, world, info, S, 42, NOW) == true)
  TER[WK] = C.T_DEEPSEA
  local ok4, why4 = V2.rebuild_fits(st, world, info, S, 42, NOW)
  check("no buildable square: no fit", ok4 == false and why4 == "no_buildable_square", why4)
  -- C.BSV2_WATER_WALL (2026-12-11): a river square takes a road, then the
  -- wall, so it is buildable (the walk decides); off: the old no fit.
  TER[WK] = C.T_RIVER
  local ok5, why5 = V2.rebuild_fits(st, world, info, S, 42, NOW)
  check("river with water walls: buildable (walk decides)", ok5 == false and why5 ~= "no_buildable_square", why5)
  local ww = C.BSV2_WATER_WALL
  C.BSV2_WATER_WALL = false
  ok5, why5 = V2.rebuild_fits(st, world, info, S, 42, NOW)
  check("river, water walls off: no buildable square", ok5 == false and why5 == "no_buildable_square", why5)
  C.BSV2_WATER_WALL = ww
  TER[WK] = C.T_GRASS
  S.v2.f1 = NOW - 200
  check("pill not firing: fits", V2.rebuild_fits(st, world, info, S, 42, NOW) == true)
  S.v2.f1 = NOW - 5
  TER[WK] = C.T_HALFBUILD
  check("no wall missing: fits", V2.rebuild_fits(st, world, info, S, 42, NOW) == true)
end

print("3. verdict on the bare pad (ex12_iv42)")
do
  reset()
  local st, world, info, S = mk({ iv = 42, ago = 5, armour = 21 })
  TER[WK] = C.T_GRASS
  WALK = 15
  C.BSV2_EXPOSED_REBUILD_FIT = true
  local why = V2.verdict(st, world, info, S, nil, NOW, X)
  check("on, iv 42, no fit: leave (pill outshoots the base)",
        why and why:find("^no_rebuild%(walk=15%+35>42%-1 wall=%(101,131%)%) rate="), why)
  if HAS_PRINT2 then
    check("on: no_rebuild_fit logged", log_has("no_rebuild_fit pad=(102,131) iv=42 why=walk=15+35>42-1") ~= nil, LOG[#LOG])
  end
  local n0 = #LOG
  V2.verdict(st, world, info, S, nil, NOW + 1, X)
  local again = false
  for i = n0 + 1, #LOG do if LOG[i]:find("no_rebuild_fit", 1, true) then again = true end end
  check("on: logged once per reason", not again)
  WALK = 6
  check("on, iv 42, fits: stay (the rebuild goes)", V2.verdict(st, world, info, S, nil, NOW, X) == nil)
  WALK = 15
  C.BSV2_EXPOSED_REBUILD_FIT = false
  check("off: the plan stays (old)", V2.verdict(st, world, info, S, nil, NOW, X) == nil)
  C.BSV2_EXPOSED_REBUILD_FIT = true
  -- a slow pill the base outgains: stay exposed even with no rebuild
  reset()
  local st2, world2, info2, S2 = mk({ iv = 60, ago = 5, armour = 21 })
  TER[WK] = C.T_GRASS
  WALK = 30
  check("on, iv 60, walk 30: no fit, but 46/60 < 1: stay", V2.verdict(st2, world2, info2, S2, nil, NOW, X) == nil)
  check("on, iv 60, base 14 short of 15+5x6: leave base_armour",
        (V2.verdict(st2, world2, info2, S2, 14, NOW, X) or ""):find("base_armour", 1, true) ~= nil)
end

print("4. no deadlock with PAD_LEAVE_SURVIVE_TURN: an exposed tank never holds")
do
  reset()
  local PS0 = C.PAD_LEAVE_SURVIVE_TURN
  C.PAD_LEAVE_SURVIVE_TURN = true
  local st, world, info, S = mk({ iv = 42, ago = 1, armour = 6 })
  TER[WK] = C.T_GRASS
  WALK = 15
  local why = V2.verdict(st, world, info, S, nil, NOW, X)
  local hold = V2.leave_hold(st, info, S, nil, NOW, X, "bsv2", why, nil)
  check("leave verdict", why ~= nil, why)
  check("leave_hold: go (no front wall, no gain)", hold == false, hold)
  C.PAD_LEAVE_SURVIVE_TURN = PS0
end

_G.cpf_lgm_travel_ticks_map = nil
C.BSV2_EXPOSED_REBUILD_FIT = K0
print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
