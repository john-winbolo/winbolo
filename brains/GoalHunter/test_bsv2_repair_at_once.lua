-- =========================================================================
-- test_bsv2_repair_at_once.lua -- standalone unit tests (2026-12-11) for
-- C.BSV2_REPAIR_AT_ONCE (base_shield_v2.lua M.needs_repair, M.gate,
-- M.lands_at_fire, M.track):
--   1. knob: default on, KEEL / MAST off.
--   2. needs_repair: on, a half wall is repair work from hit 3 (one before
--      BSV2_REPAIR_AT_HITS); off: from hit 4.
--   3. gate, iv 42 (arena ex9_iv42_on): hit 3 counted, the send comes before
--      hit 4 lands, timed so the man steps on just after it (the step-on
--      window). Hit 4 counted (the window missed): no send in the next two
--      intervals (each would step on after the rubble hit). Off: the old
--      gate sends in the gap before hit 5 (the late send).
--   4. gate, hit 4 still in flight (a far pill): the send steps on after it.
--   5. lands_at_fire: pill (101,132) beside the wall (101,131): yes; pill 3
--      W of the pad: no.
--   6. track: the fire seen in the tick the full wall turns half (the pill
--      beside the wall) is hit 1, not hit 2; off: 2 (the old double count).
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_bsv2_repair_at_once.lua
-- The setup below is a copy of test_bsv2_repair_one_left.lua's.
-- =========================================================================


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
local PMX, PMY = 99, 131          -- pill 3 W of the pad (mk's default)
local function reset()
  for k in pairs(TER) do TER[k] = nil end
  for i = #LOG, 1, -1 do LOG[i] = nil end
  C.SHOT_SIM_ENGINE_EXACT = true
  C.BASE_SHIELD_V2_PLAN, C.BASE_SHIELD_V2_SCHED, C.BASE_SHIELD_V2_STAY = true, true, true
end
-- one loop record: pad, pill, the wall the plan gives, the park point
local function mk(opts)
  opts = opts or {}
  local pill = { mx = opts.pmx or PMX, my = opts.pmy or PMY, anger = opts.anger or 0, anger_tick = opts.anger_tick or 1000,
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
local st0, _, _, S0 = mk()
local W = S0.walls[1]
local WK = W.my * 256 + W.mx
print(string.format("setup: pad (%d,%d) pill (%d,%d) wall (%d,%d)", TX, TY, PMX, PMY, W.mx, W.my))

local KNOB0 = C.BSV2_REPAIR_AT_ONCE
print("1. knob")
check("default on", C.BSV2_REPAIR_AT_ONCE == true)
check("keel off", C.PRESETS.keel.BSV2_REPAIR_AT_ONCE == false)
check("mast off", C.PRESETS.mast.BSV2_REPAIR_AT_ONCE == false)

print("2. needs_repair")
C.BSV2_REPAIR_ONE_LEFT = true
do
  local st = {}
  TER[WK] = C.T_HALFBUILD
  C.BSV2_REPAIR_AT_ONCE = true
  V2.hits_tab(st)[WK] = 2
  check("on: hit 2: no", not V2.needs_repair(st, W.mx, W.my, 42))
  V2.hits_tab(st)[WK] = 3
  check("on: hit 3: repair work (the gate times it)", V2.needs_repair(st, W.mx, W.my, 42))
  C.BSV2_REPAIR_AT_ONCE = false
  check("off: hit 3: no", not V2.needs_repair(st, W.mx, W.my, 42))
  V2.hits_tab(st)[WK] = 4
  check("off: hit 4: repair", V2.needs_repair(st, W.mx, W.my, 42))
  TER[WK] = nil
end

-- the gate's sends over [t0, t1] for a half wall with n hits, its last
-- landing at L, interval I
local function sends(n, L, I, t0, t1, knob)
  reset()
  C.BSV2_REPAIR_AT_ONCE = knob
  local st, w, info, S = mk()
  TER[WK] = C.T_HALFBUILD
  V2.hits_tab(st)[WK] = n
  S.v2 = { land = { [WK] = L }, f1 = L, iv = I }
  local out, why = {}, {}
  for now = t0, t1 do
    local ok, wy = V2.gate(st, w, info, S, W, "repair", now, X)
    if ok then out[#out + 1] = now else why[now] = wy end
  end
  local walk = V2.walk_gt(info.tankx / 256, info.tanky / 256, W.mx, W.my)
  TER[WK] = nil
  return out, walk, why
end

print("3. gate, iv 42")
do
  local I, L3 = 42, 1000          -- hit 3 landed at 1000; hit 4 lands at 1042
  local s, walk = sends(3, L3, I, L3 + 1, L3 + I, true)
  local first = s[1]
  check("on, hit 3: a send before hit 4 lands", first and first < L3 + I, first)
  local r = first and (first + walk - (L3 + I))
  check(string.format("on, hit 3: the man steps on %d..%d after hit 4 (walk %d)", C.BSV2_STEP_ON_LO,
        C.BSV2_STEP_ON_HI, walk), r and r >= C.BSV2_STEP_ON_LO and r <= C.BSV2_STEP_ON_HI, r)
  local s4, _, why4 = sends(4, L3 + I, I, L3 + I + 1, L3 + 3 * I, true)
  check("on, hit 4 counted: no send in the next two intervals", #s4 == 0, s4[1])
  local late = false
  for _, wy in pairs(why4) do if wy:find("^late") then late = true end end
  check("on, hit 4 counted: the step-on window says late", late)
  local so = sends(4, L3 + I, I, L3 + I + 1, L3 + 2 * I, false)
  check("off, hit 4: the old gate sends late in the gap (steps on after hit 5)",
        so[1] and so[1] + walk > L3 + 2 * I, so[1])
end

print("4. gate, hit 4 in flight")
do
  local I, L4 = 42, 1030           -- hit 4 counted at its fire, lands at 1030
  local s, walk = sends(4, L4, I, 1000, 1029, true)
  local first = s[1]
  local r = first and (first + walk - L4)
  check("on: a send that steps on just after the in-flight hit 4",
        r and r >= C.BSV2_STEP_ON_LO and r <= C.BSV2_STEP_ON_HI, first)
end

print("5. lands_at_fire")
do
  reset()
  local _, _, info = mk()
  local near = { mx = 101, my = 132 }
  info.tankx, info.tanky = 102.5 * 256, 131.3 * 256
  check("pill (101,132), wall (101,131): lands in its fire tick",
        V2.lands_at_fire(near, info, 131 * 256 + 101, X))
  local far = { mx = PMX, my = PMY }
  info.tankx, info.tanky = TX * 256 + 128, TY * 256 + 128
  check("pill 3 W, wall beside the pad: not in its fire tick",
        not V2.lands_at_fire(far, info, W.my * 256 + W.mx, X))
end

print("6. track: first hit with the pill beside the wall")
for _, knob in ipairs({ true, false }) do
  reset()
  C.BSV2_REPAIR_AT_ONCE = knob
  local st, w, info, S = mk({ pmx = 101, pmy = 132 })
  -- the ex9 wall and park point
  S.walls = { { mx = 101, my = 131 } }
  local k = 131 * 256 + 101
  info.tankx, info.tanky = 102.5 * 256, 131.3 * 256
  TER[k] = C.T_BUILDING
  V2.track(st, w, info, S, 1000, X)
  check(string.format("%s: full wall: 0", knob and "on" or "off"), V2.hits_tab(st)[k] == 0, V2.hits_tab(st)[k])
  TER[k] = C.T_HALFBUILD
  S.pill._heard_fire = 1001
  V2.track(st, w, info, S, 1001, X)
  local want = knob and 1 or 2
  check(string.format("%s: fire seen as the wall turns half: hit %d", knob and "on" or "off", want),
        V2.hits_tab(st)[k] == want, V2.hits_tab(st)[k])
  S.pill._heard_fire = 1043
  V2.track(st, w, info, S, 1043, X)
  check(string.format("%s: next fire: hit %d", knob and "on" or "off", want + 1),
        V2.hits_tab(st)[k] == want + 1, V2.hits_tab(st)[k])
  TER[k] = nil
end

C.BSV2_REPAIR_AT_ONCE = KNOB0
print(string.format("%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
