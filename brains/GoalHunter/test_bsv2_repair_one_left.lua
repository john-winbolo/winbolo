-- =========================================================================
-- test_bsv2_repair_one_left.lua -- standalone unit tests (2026-12-11) for
-- C.BSV2_REPAIR_ONE_LEFT (base_shield_v2.lua M.repair_at_hits,
-- M.repair_min_iv, M.lag_gt, the repair gate, M.sustainable):
--   1. on: repair after hit 4 at every interval; off: hit 3 under iv 50.
--   2. on: the repair gate opens at STEP_ON_HI + ONSQUARE_GT + FIRE_SAME_GT
--      + lag (40 with no lag); off: the fixed 45. Intervals 40..100.
--   3. lag: info.ping_ms adds (ping + 10) / 20 gt (the engine's split);
--      heavy lag past the interval means no repair; the lag is ignored
--      with the knob off; no ping (a bot inside the server) = no lag.
--   4. presets: KEEL / MAST off.
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_bsv2_repair_one_left.lua
-- The setup below is a copy of test_base_shield_v2_sched.lua's.
-- =========================================================================

package.path = "./?.lua;" .. package.path

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })
_G.print2 = function(s) LOG[#LOG + 1] = tostring(s) end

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
local function count_log(pat)
  local n = 0
  for i = 1, #LOG do if LOG[i]:find(pat) then n = n + 1 end end
  return n
end
local X = { pill_range = 2048, pill_attack_ticks = 100, pill_attack_min_ticks = 6,
            pill_angry_divisor = 2, pill_cooldown_ticks = 32, lgm_build_ticks = 20,
            shell_damage = 5, tank_full_armour = 40, tank_full_shells = 40 }
local TX, TY = 102, 131
local PMX, PMY = 99, 131          -- pill 3 W of the pad
local function reset()
  for k in pairs(TER) do TER[k] = nil end
  for i = #LOG, 1, -1 do LOG[i] = nil end
  C.SHOT_SIM_ENGINE_EXACT = true
  C.BASE_SHIELD_V2_PLAN, C.BASE_SHIELD_V2_SCHED, C.BASE_SHIELD_V2_STAY = true, true, true
end
-- one loop record: pad, pill, the wall the plan gives, the park point
local function mk(opts)
  opts = opts or {}
  local pill = { mx = PMX, my = PMY, anger = opts.anger or 0, anger_tick = opts.anger_tick or 1000,
                 owner = "hostile", health = 15 }
  local state = { tick = 1000, perc = { enemy_tanks = {}, pill_threats = { { pill = pill, id = 15, dist = 3 } } },
                  builder = { mode = "opportunistic" } }
  local world = { pills = { [15] = pill }, bases = {}, pill_at = {}, base_at = {} }
  local walls, pk = V2.plan(state, world, pill, TX, TY)
  local info = { tankx = pk.wx, tanky = pk.wy, man_status = C.LGM_INTANK, trees = opts.trees or 8,
                 armour = opts.armour or 10, shells = opts.shells or 40, objects = {}, base = { x = TX, y = TY } }
  local S = { bmx = TX, bmy = TY, pill = pill, park = pk, walls = {}, built = {} }
  for _, w in ipairs(pk.wsq) do S.walls[#S.walls + 1] = { mx = w.mx, my = w.my } end
  state._bss = S
  return state, world, info, S, pk, walls
end

reset()
local st0, _, _, S0, pk0, w0 = mk()
local W = S0.walls[1]
local WK = W.my * 256 + W.mx
print(string.format("setup: pad (%d,%d) pill (%d,%d) wall (%d,%d) park (%d,%d) margin %d",
  TX, TY, PMX, PMY, W.mx, W.my, pk0.i, pk0.j, pk0.margin))
check("setup: one new wall", #w0 == 1)

local KNOB0 = C.BSV2_REPAIR_ONE_LEFT

check("default on", C.BSV2_REPAIR_ONE_LEFT == true)
check("keel off", C.PRESETS.keel.BSV2_REPAIR_ONE_LEFT == false)
check("mast off", C.PRESETS.mast.BSV2_REPAIR_ONE_LEFT == false)

-- a round trip that the engine splits into exactly `lag` ticks
local function lag_info(lag) return { ping_ms = 20 * lag } end

print("1. repair_at_hits")
C.BSV2_REPAIR_ONE_LEFT = true
do
  local ok = true
  for I = 6, 120 do if V2.repair_at_hits(I) ~= 4 then ok = false end end
  check("on: hit 4 at every interval 6..120 and nil", ok and V2.repair_at_hits(nil) == 4)
end
C.BSV2_REPAIR_ONE_LEFT = false
check("off: iv 49 -> 3, iv 50 -> 4, nil -> 3",
      V2.repair_at_hits(49) == 3 and V2.repair_at_hits(50) == 4 and V2.repair_at_hits(nil) == 3)
do
  local st = { }
  local S = { }
  TER[WK] = C.T_HALFBUILD
  V2.hits_tab(st)[WK] = 3
  C.BSV2_REPAIR_ONE_LEFT = true
  local AT_ONCE0 = C.BSV2_REPAIR_AT_ONCE
  C.BSV2_REPAIR_AT_ONCE = false   -- test_bsv2_repair_at_once.lua has the send-early rule
  check("on: hit 3, iv 46: no repair yet", not V2.needs_repair(st, W.mx, W.my, 46))
  C.BSV2_REPAIR_AT_ONCE = AT_ONCE0
  C.BSV2_REPAIR_ONE_LEFT = false
  check("off: hit 3, iv 46: repair", V2.needs_repair(st, W.mx, W.my, 46))
  V2.hits_tab(st)[WK] = 4
  C.BSV2_REPAIR_ONE_LEFT = true
  check("on: hit 4, iv 46: repair", V2.needs_repair(st, W.mx, W.my, 46))
  TER[WK] = nil
end

print("2. repair_min_iv, no lag")
do
  local inf = {}
  C.BSV2_REPAIR_ONE_LEFT = true
  local need = C.BSV2_STEP_ON_HI + C.BSV2_ONSQUARE_GT + C.BSV2_FIRE_SAME_GT
  check("on: need = 2 + 35 + 3 = 40", V2.repair_min_iv(inf) == need and need == 40, V2.repair_min_iv(inf))
  check("on: nil info = no lag", V2.repair_min_iv(nil) == 40)
  C.BSV2_REPAIR_ONE_LEFT = false
  check("off: 45", V2.repair_min_iv(inf) == 45)
end

-- the gate over 40..100: does a repair send ever pass in 2 intervals?
local function gate_opens(I, lag)
  reset()
  local st, w, info, S = mk()
  info.ping_ms = 20 * lag
  TER[WK] = C.T_HALFBUILD
  S.v2 = { land = { [WK] = 1003 }, f1 = 1000, iv = I }
  local any, why0 = false, nil
  for now = 1004, 1004 + 2 * I do
    local ok, why = V2.gate(st, w, info, S, W, "repair", now, X)
    if ok then any = true end
    why0 = why0 or why
  end
  return any, why0
end
for _, knob in ipairs({ true, false }) do
  C.BSV2_REPAIR_ONE_LEFT = knob
  local lo = knob and 40 or 45
  local bad = {}
  for I = 40, 100 do
    local any = gate_opens(I, 0)
    if any ~= (I >= lo) then bad[#bad + 1] = I end
  end
  check(string.format("%s, lag 0: gate opens exactly at iv >= %d over 40..100", knob and "on" or "off", lo),
        #bad == 0, table.concat(bad, ","))
end
C.BSV2_REPAIR_ONE_LEFT = true
do
  local any, why = gate_opens(39, 0)
  check("on, iv 39: refused with the derived need", not any and why == "iv=39<40 lag=0", why)
end

print("3. lag")
C.BSV2_REPAIR_ONE_LEFT = true
check("ping split: nil 0, 0 0, 9 0, 10 1, 29 1, 100 5, 200 10, 600 30",
      V2.lag_gt({}) == 0 and V2.lag_gt({ ping_ms = 0 }) == 0 and V2.lag_gt({ ping_ms = 9 }) == 0
      and V2.lag_gt({ ping_ms = 10 }) == 1 and V2.lag_gt({ ping_ms = 29 }) == 1
      and V2.lag_gt({ ping_ms = 100 }) == 5 and V2.lag_gt({ ping_ms = 200 }) == 10
      and V2.lag_gt({ ping_ms = 600 }) == 30)
for _, lag in ipairs({ 0, 1, 3, 5, 10, 13 }) do
  local inf = lag_info(lag)
  check(string.format("lag %d: need %d", lag, 40 + lag), V2.lag_gt(inf) == lag and V2.repair_min_iv(inf) == 40 + lag,
        V2.repair_min_iv(inf))
  local bad = {}
  for _, I in ipairs({ 40, 43, 45, 49, 50, 53, 60 }) do
    if gate_opens(I, lag) ~= (I >= 40 + lag) then bad[#bad + 1] = I end
  end
  check(string.format("lag %d: gate opens only at iv >= %d", lag, 40 + lag), #bad == 0, table.concat(bad, ","))
end
do
  local any, why = gate_opens(50, 13)
  check("heavy lag 13, iv 50: no repair", not any and why == "iv=50<53 lag=13", why)
  C.BSV2_REPAIR_ONE_LEFT = false
  check("off: lag ignored (45)", V2.repair_min_iv(lag_info(13)) == 45)
  C.BSV2_REPAIR_ONE_LEFT = true
end

print("4. sustainable / stay")
do
  C.BSV2_REPAIR_ONE_LEFT = true
  check("on: iv 42 sustainable", V2.sustainable(42, 10000, nil, lag_info(0)))
  check("on: iv 39 not (5 x 39 < 10000)", not V2.sustainable(39, 10000, nil, lag_info(0)))
  check("on, lag 5: iv 42 not", not V2.sustainable(42, 10000, nil, lag_info(5)))
  C.BSV2_REPAIR_ONE_LEFT = false
  check("off: iv 42 not, iv 45 yes", not V2.sustainable(42, 10000, nil, lag_info(5))
        and V2.sustainable(45, 10000, nil, lag_info(5)))
end

C.BSV2_REPAIR_ONE_LEFT = KNOB0
print(string.format("%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
