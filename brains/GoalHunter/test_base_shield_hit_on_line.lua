-- =========================================================================
-- test_base_shield_hit_on_line.lua -- standalone unit tests (2026-12-11) for
-- C.BASE_SHIELD_HIT_ON_LINE: builder.lua decide's on-hit base shield
-- ("Priority 0.5") puts its wall only on a pad ring square that the pill's
-- shell to the tank flies over (base_shield_v2 M.ring_on_line).
-- Arena ex17_seablock_off (combined 47d877ded): pad (102,131), calm pill
-- (97,126), deep sea on the pill-side ring squares W NW N NE SW; the old
-- angle pick built on E (103,131), the far side, which stops nothing.
--   1. knobs: default true, KEEL and MAST false.
--   2. the ring_on_line walk: the diagonal shell crosses only pill-side squares.
--   3. ex17 seablock, knob on: no wall (none on the line); knob off: E (old).
--   4. open grass: the pick is on the line (knob on), the same as the old pick.
--   5. a river square on the line: road first, then (on road) the wall;
--      too few trees for both: no wall.
--   6. pill / base square on the line: no wall there.
--   7. no engine-exact walk: the old angle pick.
-- No engine: terrain and the walks are stubs; the shell walk is the
-- classic-rules engine walk (as test_base_shield_v2.lua).
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_base_shield_hit_on_line.lua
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

-- Engine pill-shell walk, classic rules (copy of test_base_shield_v2.lua).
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
local function sim(ox, oy, tx, ty, shooter, sight, tanks, owner)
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
_G.cpf_simulate_shot_with_tanks = sim

local C      = require("constants")
local cpf    = require("cpathfinder")
local danger = require("danger")
local B      = require("builder")
local BP     = require("builder_pool")
local V2     = require("base_shield_v2")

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
local function count_log(pat)
  local n = 0
  for i = 1, #LOG do if LOG[i]:find(pat) then n = n + 1 end end
  return n
end
local function fmt(c) return c and string.format("%s@(%d,%d)", c.action, c.x, c.y) end

-- ex17: pad (102,131), calm neutral pill (97,126), tank on the pad centre.
local BX, BY, PX, PY = 102, 131, 97, 126
local KNOB0 = C.BASE_SHIELD_HIT_ON_LINE

local function mk(opts)
  opts = opts or {}
  for k in pairs(TER) do TER[k] = nil end
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local info = { tankx = (opts.tx or (BX + 0.5)) * 256, tanky = (opts.ty or (BY + 0.5)) * 256,
                 man_status = C.LGM_INTANK, inboat = false,
                 trees = opts.trees or 14, carried_pills = 0, speed = 0,
                 direction = 0, mines = 0, shells = 2, armour = 22,
                 player_number = 0, objects = {}, base = { x = BX, y = BY } }
  local goal = { kind = "refuel_at_base", mx = BX, my = BY, target_id = 1 }
  local pill = { mx = PX, my = PY, anger = 0, owner = "neutral", health = 15 }
  local state = { tick = 476, goal = goal, took_damage_this_tick = true,
                  builder = { mode = "opportunistic", need_trees = 0 },
                  pf = { next_mx = -1, next_my = -1, status = "idle" },
                  perc = { threat_at_tank = 0, enemy_tanks = {},
                           pill_threats = { { pill = pill, id = 1, dist = 7, anger = 0 } } } }
  local b1 = { mx = BX, my = BY, owner = "friendly" }
  local world = { pills = { [1] = pill }, bases = { [1] = b1 }, pill_at = {},
                  base_at = { [BY * 256 + BX] = { id = 1, base = b1 } } }
  return state, world, info, goal
end
local function decide(st, w, inf)
  local saved = BP.rung
  BP.rung = function() return nil end
  local c = B.decide(st, w, inf, st.tick)
  BP.rung = saved
  return c
end
local function wall(st)
  local t = st.builder.mode == "base_shield" and st.builder.wall_target
  return t and string.format("(%d,%d)", t.mx, t.my) or "none"
end
local function seablock()
  -- the pill..pad box and the pill-side ring squares W NW N NE SW
  for y = PY, BY do
    for x = PX, BX do
      if not (x == BX and y == BY) and not (x == PX and y == PY) then TER[y * 256 + x] = C.T_DEEPSEA end
    end
  end
  for _, s in ipairs({ { 101, 131 }, { 101, 130 }, { 102, 130 }, { 103, 130 }, { 101, 132 } }) do
    TER[s[2] * 256 + s[1]] = C.T_DEEPSEA
  end
end

print("1. knobs")
check("BASE_SHIELD_HIT_ON_LINE default true", KNOB0 == true)
check("PRESETS.keel false", C.PRESETS.keel.BASE_SHIELD_HIT_ON_LINE == false)
check("PRESETS.keel_focus copies it", C.PRESETS.keel_focus.BASE_SHIELD_HIT_ON_LINE == false)
check("PRESETS.mast false", C.PRESETS.mast.BASE_SHIELD_HIT_ON_LINE == false)

print("2. ring_on_line")
local LINE
do
  local l = V2.ring_on_line(PX, PY, BX, BY, (BX + 0.5) * 256, (BY + 0.5) * 256)
  local set, txt = {}, {}
  for _, sk in ipairs(l or {}) do
    set[sk] = true
    txt[#txt + 1] = string.format("(%d,%d)", sk % 256, math.floor(sk / 256))
  end
  LINE = set
  check("diagonal shell crosses ring squares", l and #l >= 1, table.concat(txt, " "))
  local far = false
  for _, sk in ipairs(l or {}) do
    local mx, my = sk % 256, math.floor(sk / 256)
    if mx > BX or my > BY then far = true end
  end
  check("only pill-side ring squares (none east or south of the pad)", not far, table.concat(txt, " "))
  check("E (103,131) and S (102,132) are not on it", not set[BY * 256 + 103] and not set[132 * 256 + BX])
  -- a shell that misses (tank out of range): empty
  local m = V2.ring_on_line(PX, PY, BX, BY, (BX + 20.5) * 256, (BY + 0.5) * 256)
  check("tank out of reach: empty list", m and #m == 0, m and #m)
end

print("3. ex17 seablock")
do
  C.BASE_SHIELD_HIT_ON_LINE = true
  local st, w, inf = mk(); seablock()
  local c = decide(st, w, inf)
  check("knob on: no base_shield wall", st.builder.mode ~= "base_shield", wall(st))
  check("knob on: no BUILD", not (c and c.action == BUILDMODE_BUILD), fmt(c))
  if HAS_PRINT2 then
    check("knob on: BASE_SHIELD_HIT_LINE pick=none logged",
          count_log("^BASE_SHIELD_HIT_LINE t=476 pad=%(102,131%) pill=%(97,126%) .* pick=none%(no_wall_spot%)$") == 1, LOG[#LOG])
  end
  C.BASE_SHIELD_HIT_ON_LINE = false
  st, w, inf = mk(); seablock()
  c = decide(st, w, inf)
  check("knob off: the old angle pick E (103,131)", wall(st) == "(103,131)", wall(st))
  check("knob off: no HIT_LINE log", count_log("BASE_SHIELD_HIT_LINE") == 0)
  C.BASE_SHIELD_HIT_ON_LINE = true
  -- seablockE (ex17e): E deep sea too; old pick S (102,132), new none.
  C.BASE_SHIELD_HIT_ON_LINE = false
  st, w, inf = mk(); seablock(); TER[BY * 256 + 103] = C.T_DEEPSEA
  decide(st, w, inf)
  check("seablockE knob off: old pick S (102,132)", wall(st) == "(102,132)", wall(st))
  C.BASE_SHIELD_HIT_ON_LINE = true
  st, w, inf = mk(); seablock(); TER[BY * 256 + 103] = C.T_DEEPSEA
  decide(st, w, inf)
  check("seablockE knob on: no wall", wall(st) == "none", wall(st))
end

print("4. open grass")
do
  C.BASE_SHIELD_HIT_ON_LINE = true
  local st, w, inf = mk()
  local c = decide(st, w, inf)
  local t = st.builder.wall_target
  check("knob on: a wall", st.builder.mode == "base_shield" and t ~= nil, wall(st))
  check("knob on: on the shell line", t and LINE[t.my * 256 + t.mx], wall(st))
  check("knob on: NW (101,130) (the angle pick among the line squares)", wall(st) == "(101,130)", wall(st))
  check("decide: BUILD there", c and c.action == BUILDMODE_BUILD and c.x == 101 and c.y == 130, fmt(c))
  C.BASE_SHIELD_HIT_ON_LINE = false
  st, w, inf = mk()
  decide(st, w, inf)
  check("knob off: the same square (old pick)", wall(st) == "(101,130)", wall(st))
  C.BASE_SHIELD_HIT_ON_LINE = true
  -- tank shoved to the pad's NE corner: the line moves, the pick stays on it
  st, w, inf = mk({ tx = BX + 0.85, ty = BY + 0.15 })
  local l = V2.ring_on_line(PX, PY, BX, BY, inf.tankx, inf.tanky)
  local set = {}
  for _, sk in ipairs(l) do set[sk] = true end
  decide(st, w, inf)
  t = st.builder.wall_target
  check("tank at the NE corner: pick on that line", t and set[t.my * 256 + t.mx], wall(st))
end

print("5. river on the line")
do
  C.BASE_SHIELD_HIT_ON_LINE = true
  local st, w, inf = mk({ trees = 14 })
  -- every line square river, the rest deep sea
  seablock()
  for sk in pairs(LINE) do TER[sk] = C.T_RIVER end
  local c = decide(st, w, inf)
  local t = st.builder.wall_target
  check("river square on the line: the wall target", t and LINE[t.my * 256 + t.mx], wall(st))
  check("decide: ROAD there first", c and c.action == BUILDMODE_ROAD and t and c.x == t.mx and c.y == t.my, fmt(c))
  if HAS_PRINT2 then
    check("ROAD dispatch logged", count_log("BUILDER_WALL_DISPATCH .*action=ROAD .*river: road, then wall") == 1, LOG[#LOG])
  end
  -- after the road: BUILD on the same square
  TER[t.my * 256 + t.mx] = C.T_ROAD
  st.took_damage_this_tick = false
  c = decide(st, w, inf)
  check("road laid: BUILD the wall there", c and c.action == BUILDMODE_BUILD and c.x == t.mx and c.y == t.my, fmt(c))
  -- too few trees for road + wall
  st, w, inf = mk({ trees = C.BASE_SHIELD_BUILD_COST + C.ROAD_RIVER_COST - 1 })
  seablock()
  for sk in pairs(LINE) do TER[sk] = C.T_RIVER end
  decide(st, w, inf)
  check("trees under road + wall: no wall", wall(st) == "none", wall(st))
  -- knob off: river is never picked (old BAD_TERRAIN rule)
  C.BASE_SHIELD_HIT_ON_LINE = false
  st, w, inf = mk({ trees = 14 })
  seablock()
  for sk in pairs(LINE) do TER[sk] = C.T_RIVER end
  decide(st, w, inf)
  t = st.builder.wall_target
  check("knob off: not a river square", not (t and TER[t.my * 256 + t.mx] == C.T_RIVER), wall(st))
  C.BASE_SHIELD_HIT_ON_LINE = true
end

print("6. pill / base square on the line")
do
  C.BASE_SHIELD_HIT_ON_LINE = true
  local st, w, inf = mk()
  -- every ring square off the line deep sea; each line square holds a pill
  -- (any owner) or a base
  seablock()
  for sk in pairs(LINE) do TER[sk] = nil end
  local n = 1
  for sk in pairs(LINE) do
    n = n + 1
    if n % 2 == 0 then
      w.pills[n] = { mx = sk % 256, my = math.floor(sk / 256), owner = "hostile", health = 15 }
    else
      local b = { mx = sk % 256, my = math.floor(sk / 256), owner = "hostile" }
      w.bases[n] = b
      w.base_at[sk] = { id = n, base = b }
    end
  end
  decide(st, w, inf)
  check("pill / base on every line square: no wall", wall(st) == "none", wall(st))
end

print("7. no engine-exact shell walk")
do
  C.BASE_SHIELD_HIT_ON_LINE = true
  local E0 = C.SHOT_SIM_ENGINE_EXACT
  C.SHOT_SIM_ENGINE_EXACT = false
  local st, w, inf = mk(); seablock()
  decide(st, w, inf)
  check("old angle pick E (103,131)", wall(st) == "(103,131)", wall(st))
  C.SHOT_SIM_ENGINE_EXACT = E0
end

C.BASE_SHIELD_HIT_ON_LINE = KNOB0
print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
