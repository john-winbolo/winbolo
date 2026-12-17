-- =========================================================================
-- test_base_shield_pill_at_pad.lua -- standalone unit tests (2026-12-10)
-- for C.BASE_SHIELD_PILL_AT_PAD. Debug session
-- 20261209_235434_3_helm100c_g016 bot0, brain ticks 46400-46765:
--   BASE_SHIELD_SUSTAIN t=46400 plan pad=(109,115) pill=(116,113) walls+=(110,115)
--   BASE_SHIELD_SUSTAIN t=46538 end pad=(109,115) why=pill_gone pill=(116,113)
-- Each pill hit pushed the tank 1 tile west to (108,115). The pill is 9
-- steps from the pad but 10 from the tank, so it left the tank-range
-- perception list (PILL_RANGE_MAP 9) and the shield ended on every hit.
-- Checks: knobs; shoved to (108,115) with the pill still covering the pad:
-- the shield goes on (knob on) / ends pill_gone (knob off); the pill dead,
-- ours, carried, or out of range of the pad: pill_gone with the knob on.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_base_shield_pill_at_pad.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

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
-- 2026-12-06: these checks pin the rules before BASE_SHIELD_V2_* (the v2
-- rules have their own tests, test_base_shield_v2*.lua).
C.BASE_SHIELD_V2_PLAN, C.BASE_SHIELD_V2_SCHED, C.BASE_SHIELD_V2_STAY = false, false, false
local cpf    = require("cpathfinder")
local danger = require("danger")
local B      = require("builder")
local BP     = require("builder_pool")

local SQ = require("squad")
SQ.blitz_window = function() return nil end
SQ.blitz_shot_lines = function() return nil end
local FV = require("focus_vote")
FV.may_place = function() return true end
FV.note_reserve = function() end
require("pill_cover").pill_on_square = function() return nil end
cpf.influence_at = function() return 1 end
danger.tank_fire_age = function() return nil, nil end
danger.lgm_path_safe_enhanced = function() return true end
danger.lgm_certain_death = function() return nil end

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
local function has(pat)
  for i = 1, #LOG do if LOG[i]:find(pat) then return LOG[i] end end
  return nil
end

local BSV2 = require("base_shield_v2")
BSV2.track = function() end
BSV2.verdict = function() return nil end
BSV2.base_armour = function() return 90 end
B.bsv2_sustain = function() return "sustain" end

local PX, PY = 109, 115          -- pad, base #10
local PILLX, PILLY = 116, 113    -- the shield pill
local function mk(tx, ty, pill)
  local info = { tankx = tx * 256 + 128, tanky = ty * 256 + 128, man_status = C.LGM_INTANK,
                 inboat = false, trees = 0, carried_pills = 0, speed = 0, direction = 0,
                 mines = 0, shells = 20, armour = 25, player_number = 1, objects = {} }
  local goal = { kind = "refuel_at_base", mx = PX, my = PY, target_id = 10 }
  local d = math.abs(PILLX - tx) + math.abs(PILLY - ty)
  local threats = {}
  if d <= C.PILL_RANGE_MAP and pill.health > 0 then
    threats[1] = { pill = pill, id = 4, dist = d, anger = pill.anger or 0 }
  end
  local b10 = { mx = PX, my = PY, owner = "friendly" }
  local state = { tick = 46538, goal = goal,
                  perc = { threat_at_tank = 0, enemy_tanks = {}, pill_threats = threats },
                  _bss = { bmx = PX, bmy = PY, walls = { { mx = 110, my = 115 } },
                           set = { [115 * 256 + 110] = true }, built = { [115 * 256 + 110] = true },
                           pill = { mx = PILLX, my = PILLY } } }
  local world = { pills = { [4] = pill }, bases = { [10] = b10 }, pill_at = {},
                  base_at = { [PY * 256 + PX] = { id = 10, base = b10 } } }
  return state, world, info, goal
end
local function pill(o)
  o = o or {}
  return { mx = PILLX, my = PILLY, owner = o.owner or "hostile", health = o.health or 15,
           anger = 0.5, in_tank = o.in_tank }
end
local function run(tx, ty, p)
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local state, world, info, goal = mk(tx, ty, p)
  local r = B.base_shield_sustain(state, world, info, goal, {})
  return state, r
end

C.BASE_SHIELD_SUSTAIN = true
C.BASE_SHIELD_V2_PLAN, C.BASE_SHIELD_V2_SCHED, C.BASE_SHIELD_V2_STAY = true, true, true

print("1. knobs")
check("BASE_SHIELD_PILL_AT_PAD default true", C.BASE_SHIELD_PILL_AT_PAD == true)
check("keel false", C.PRESETS.keel.BASE_SHIELD_PILL_AT_PAD == false)
check("mast false", C.PRESETS.mast.BASE_SHIELD_PILL_AT_PAD == false)
do
  local seen = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do seen[n] = true end
  check("C_NAMES has BASE_SHIELD_PILL_AT_PAD", seen.BASE_SHIELD_PILL_AT_PAD)
end

print("2. t=46538: shoved to (108,115), pill 10 from the tank, 9 from the pad")
do
  local st, r = run(108, 115, pill())
  check("perception list has no pill (10 > 9)", #st.perc.pill_threats == 0)
  check("knob on: shield goes on", st._bss ~= nil and r == "sustain", r)
  check("knob on: no pill_gone line", not has("why=pill_gone"), has("why=pill_gone"))
  C.BASE_SHIELD_PILL_AT_PAD = false
  st, r = run(108, 115, pill())
  if HAS_PRINT2 then
    check("knob off: ends pill_gone (old)", st._bss == nil and has("why=pill_gone pill=%(116,113%)$"),
          has("why=pill_gone"))
  end
  C.BASE_SHIELD_PILL_AT_PAD = true
  st, r = run(109, 115, pill())
  check("on the pad: shield goes on", st._bss ~= nil and r == "sustain", r)
end

print("3. pill no longer a threat to the pad: pill_gone")
for _, c in ipairs({
  { "dead", pill({ health = 0 }) },
  { "ours", pill({ owner = "friendly" }) },
  { "carried", pill({ in_tank = true }) },
}) do
  local st = run(108, 115, c[2])
  check(c[1] .. ": ends", st._bss == nil, st._bss)
  if HAS_PRINT2 then
    check(c[1] .. ": pill_gone (BASE_SHIELD_PILL_AT_PAD)",
          has("why=pill_gone pill=%(116,113%) %(BASE_SHIELD_PILL_AT_PAD%)"), LOG[#LOG])
  end
end
do
  local saved, savedy = PILLX, PILLY
  -- C.PILL_THREATS_EUCLID (2026-12-11): the pad range is straight-line.
  -- (117,113) is (8,2) from the pad: Manhattan 10 (out), straight 8.25 (in).
  PILLX = 117
  C.PILL_THREATS_EUCLID = false
  local st = run(109, 115, pill())
  check("(8,2), knob off: Manhattan 10 is out of range, ends", st._bss == nil, st._bss)
  C.PILL_THREATS_EUCLID = true
  st = run(109, 115, pill())
  check("(8,2), knob on: straight 8.25 is in range, shield goes on", st._bss ~= nil)
  PILLX = 119    -- (10,2): 10.2 straight, out both ways
  st = run(109, 115, pill())
  check("(10,2), knob on: out of PILL_RANGE_MAP of the pad: ends", st._bss == nil, st._bss)
  -- g08 geometry: pill (5,5) from the pad, 7.07 straight, Manhattan 10.
  PILLX, PILLY = 114, 120
  st = run(109, 115, pill())
  check("(5,5) g08, knob on: shield goes on", st._bss ~= nil)
  C.PILL_THREATS_EUCLID = false
  st = run(109, 115, pill())
  if HAS_PRINT2 then
    check("(5,5) g08, knob off: ends pill_gone (old)",
          st._bss == nil and has("why=pill_gone pill=%(114,120%)"), LOG[#LOG])
  end
  C.PILL_THREATS_EUCLID = true
  PILLX, PILLY = saved, savedy
  st = run(109, 115, pill({ owner = "neutral" }))
  check("neutral pill in range: shield goes on", st._bss ~= nil)
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
