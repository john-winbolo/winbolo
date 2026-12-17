-- =========================================================================
-- test_base_shield_sustain.lua -- standalone unit tests (2026-12-06) for
-- C.BASE_SHIELD_SUSTAIN. Andrew: "It should sustain a recharge while
-- grabbing trees as needed and rebuilding the wall to charge longer." and
-- "And it should be able to do it without losing builder." Debug session
-- 20261206_014555_1_shakedown_bcb: refuel_at_base #12 (102,131), pill #15
-- (101,132) on the pad corner.
--   1. knobs: default true, KEEL and MAST false, C_NAMES.
--   2. half wall on the plan: repair (cost 1), decide BUILD there.
--   3. wall seen up, then rubble: rebuild. Rubble never seen up: build.
--   4. trees 0, forest near: harvest, the tank keeps its park point, the
--      builder comes back, then the wall is built.
--   5. far straight pill (97,131): a forest whose walk crosses the shell
--      line is skipped, a safe one is picked; with only the unsafe one,
--      give_up why=no_safe_forest.
--   6. enemy tank near a forest: that forest refused, another picked; with
--      only that forest, hold.
--   7. builder dead: give_up why=builder_dead, no order.
--   8. pill shell due on the wall square while he is on it: hold; in the
--      reload gap: sent.
--   9. knob off: the old behaviour (no repair, no harvest, no park point
--      with trees short).
-- The shell walk is a Lua port of the engine's (copied from
-- test_base_shield_close_pill.lua). Terrain and the LGM walks are stubs.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_base_shield_sustain.lua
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
-- 2026-12-10: the fixture lists the shield pill in perception only (no
-- world pill unless opts.guns), and the last-line checks read the give_up
-- line: BASE_SHIELD_PILL_AT_PAD and BASE_SHIELD_NOFOREST_REJECT_TICKS have
-- their own tests (test_base_shield_pill_at_pad.lua,
-- test_base_shield_noforest_reject.lua).
C.BASE_SHIELD_PILL_AT_PAD, C.BASE_SHIELD_NOFOREST_REJECT_TICKS = false, 0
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
local function count_log(pat)
  local n = 0
  for i = 1, #LOG do if LOG[i]:find(pat) then n = n + 1 end end
  return n
end

local ST = require("steering")
local TX, TY = 102, 131
local NOW = 2197
local function mk(pmx, pmy, opts)
  opts = opts or {}
  local info = { tankx = TX * 256 + 128, tanky = TY * 256 + 128,
                 man_status = opts.man or C.LGM_INTANK, inboat = false,
                 trees = opts.trees or 8, carried_pills = 0, speed = 0,
                 direction = 0, mines = 0, shells = 25, armour = 10,
                 player_number = 1, objects = {},
                 base = { x = TX, y = TY } }
  local goal = { kind = opts.kind or "refuel_at_base", mx = TX, my = TY, target_id = 12 }
  local pill = { mx = pmx, my = pmy, anger = opts.anger or 0, owner = "hostile", health = 15,
                 _heard_fire = opts.heard }
  local pdist = math.abs(pmx - TX) + math.abs(pmy - TY)
  local state = { tick = NOW, goal = goal,
                  builder = { mode = "opportunistic", need_trees = 0 },
                  pf = { next_mx = -1, next_my = -1, status = "idle" },
                  perc = { threat_at_tank = 0, enemy_tanks = opts.enemies or {},
                           pill_threats = { { pill = pill, id = 15,
                             dist = pdist, anger = pill.anger } } } }
  local b12 = { mx = TX, my = TY, owner = "friendly" }
  local world = { pills = opts.guns and { [15] = pill } or {}, bases = { [12] = b12 }, pill_at = {},
                  base_at = { [TY * 256 + TX] = { id = 12, base = b12 } } }
  return state, world, info, goal
end
local function reset(knob)
  for k in pairs(TER) do TER[k] = nil end
  for i = #LOG, 1, -1 do LOG[i] = nil end
  C.BASE_SHIELD_ANY_GOAL = true
  C.BASE_SHIELD_CLOSE_PILL = true
  C.BASE_SHIELD_CLOSE_PARK = true
  C.BASE_SHIELD_SUSTAIN = knob
end
local function fmt(c) return c and string.format("%s@(%d,%d)", c.action, c.x, c.y) or "nil" end
local function decide(st, w, inf)
  local saved = BP.rung
  BP.rung = function() return nil end
  local c = B.decide(st, w, inf, st.tick)
  BP.rung = saved
  return c
end
local function step(st, w, inf, goal)
  B.set_mode(st, w, inf, goal)
  return decide(st, w, inf)
end
local function is(c, act, x, y) return c and c.action == act and c.x == x and c.y == y end
local function last_log() return LOG[#LOG] or "" end
local function dump() for i = 1, #LOG do print("    | " .. LOG[i]) end end

print("1. knobs")
check("BASE_SHIELD_SUSTAIN default true", C.BASE_SHIELD_SUSTAIN == true)
check("PRESETS.keel false", C.PRESETS.keel and C.PRESETS.keel.BASE_SHIELD_SUSTAIN == false)
check("PRESETS.mast false", C.PRESETS.mast and C.PRESETS.mast.BASE_SHIELD_SUSTAIN == false)
check("BASE_SHIELD_REPAIR_COST 1 (engine LGM_COST_REPAIRBUILDING)", C.BASE_SHIELD_REPAIR_COST == 1)
do
  local names, at, sorted = require("pool_render").C_NAMES, nil, true
  for i, n in ipairs(names) do
    if n == "BASE_SHIELD_SUSTAIN" then at = i end
    if i > 1 and names[i - 1] > n then sorted = false end
  end
  check("pool_render C_NAMES lists it, in order", at ~= nil and names[at - 1] < "BASE_SHIELD_SUSTAIN"
        and names[at + 1] > "BASE_SHIELD_SUSTAIN", at)
end

print("2. half wall: repair")
do
  reset(true)
  TER[132 * 256 + 102] = C.T_HALFBUILD
  local st, w, inf, goal = mk(101, 132, { anger = 1.0 })
  local c = step(st, w, inf, goal)
  check("mode base_shield, act build, kind repair, cost 1",
        st.builder.mode == "base_shield" and st.builder.bss and st.builder.bss.kind == "repair"
        and st.builder.bss.cost == 1, st.builder.bss and st.builder.bss.kind)
  check("decide BUILD (102,132)", is(c, BUILDMODE_BUILD, 102, 132), fmt(c))
  if HAS_PRINT2 then
    check("repair logged", #LOG > 0 and LOG[#LOG]:find("^BASE_SHIELD_SUSTAIN t=2197 repair pad=%(102,131%) wall=%(102,132%) tt=8 trees=8 cost=1") ~= nil, last_log())
  end
  check("tank keeps its park point", goal._bsc_park ~= nil)
  -- 1 tree is enough for a repair
  reset(true)
  TER[132 * 256 + 102] = C.T_HALFBUILD
  st, w, inf, goal = mk(101, 132, { anger = 1.0, trees = 1 })
  c = step(st, w, inf, goal)
  check("1 tree: still repairs", is(c, BUILDMODE_BUILD, 102, 132), fmt(c))
end

print("3. rubble: rebuild")
do
  reset(true)
  TER[132 * 256 + 102] = C.T_BUILDING
  local st, w, inf, goal = mk(101, 132, { anger = 1.0 })
  local c = step(st, w, inf, goal)
  check("wall up, 8 trees: no order", c == nil, fmt(c))
  check("plan kept with the wall up", st._bss and #st._bss.walls >= 1, st._bss and #st._bss.walls)
  TER[132 * 256 + 102] = C.T_RUBBLE
  st.tick = NOW + 1
  c = step(st, w, inf, goal)
  check("rubble: kind rebuild", st.builder.bss and st.builder.bss.kind == "rebuild",
        st.builder.bss and st.builder.bss.kind)
  check("decide BUILD (102,132)", is(c, BUILDMODE_BUILD, 102, 132), fmt(c))
  if HAS_PRINT2 then
    check("rebuild logged", LOG[#LOG]:find("rebuild pad=%(102,131%) wall=%(102,132%) tt=6") ~= nil, last_log())
  end
  -- rubble never seen standing: build
  reset(true)
  TER[132 * 256 + 102] = C.T_RUBBLE
  st, w, inf, goal = mk(101, 132, { anger = 1.0 })
  c = step(st, w, inf, goal)
  check("rubble first seen: BUILD (102,132)", is(c, BUILDMODE_BUILD, 102, 132), fmt(c))
end

print("4. trees 0, forest near: harvest, then build")
do
  reset(true)
  TER[131 * 256 + 105] = C.T_FOREST
  local st, w, inf, goal = mk(101, 132, { anger = 1.0, trees = 0 })
  local c = step(st, w, inf, goal)
  check("act farm", st.builder.bss and st.builder.bss.act == "farm", st.builder.bss and st.builder.bss.act)
  check("decide FARM (105,131)", is(c, BUILDMODE_FARM, 105, 131), fmt(c))
  if HAS_PRINT2 then
    check("farm logged", LOG[#LOG]:find("farm pad=%(102,131%) forest=%(105,131%) d=3 trees=0 need=2") ~= nil, last_log())
  end
  local P = goal._bsc_park
  check("tank keeps its park point while he harvests", P ~= nil)
  -- he is out: the tank still drives to the park point, then brakes there
  inf.man_status = C.LGM_MOVING
  inf.man_x, inf.man_y = 104 * 256, 131 * 256
  st.tick = NOW + 1
  B.set_mode(st, w, inf, goal)
  check("builder out: park point kept", goal._bsc_park ~= nil)
  local px = P and ST.refuel_park_target(st, w, inf, goal)
  check("steering: drive to the park point", P and px == P.wx, px)
  -- back with 4 trees: farm_return, then build
  inf.man_status = C.LGM_INTANK
  inf.trees = 4
  st.tick = NOW + 2
  c = step(st, w, inf, goal)
  local fr = 0
  for i = 1, #LOG do if LOG[i]:find("farm_return pad=%(102,131%) forest=%(105,131%) trees=0%->4") then fr = fr + 1 end end
  if HAS_PRINT2 then
    check("farm_return logged once", fr == 1, fr)
  end
  check("then BUILD (102,132)", is(c, BUILDMODE_BUILD, 102, 132), fmt(c))
  -- trees 0 and no forest: no order, give_up once, old park rule (none)
  reset(true)
  st, w, inf, goal = mk(101, 132, { anger = 1.0, trees = 0 })
  c = step(st, w, inf, goal)
  check("no forest: no order", c == nil, fmt(c))
  if HAS_PRINT2 then
    check("no forest: give_up why=no_forest", LOG[#LOG]:find("give_up pad=%(102,131%) why=no_forest") ~= nil, last_log())
  end
  check("no forest: no park point", goal._bsc_park == nil)
  st.tick = NOW + 1
  step(st, w, inf, goal)
  local n = 0
  for i = 1, #LOG do if LOG[i]:find("why=no_forest") then n = n + 1 end end
  if HAS_PRINT2 then
    check("give_up logged once", n == 1, n)
  end
  -- a forest next to the pad is not harvested (it can shield the pad)
  reset(true)
  TER[130 * 256 + 103] = C.T_FOREST
  st, w, inf, goal = mk(101, 132, { anger = 1.0, trees = 0 })
  c = step(st, w, inf, goal)
  check("forest next to the pad only: no sustain harvest", st.builder.bss == nil, fmt(c))
end

print("5. far straight pill (97,131): fire line")
do
  reset(true)
  TER[130 * 256 + 99] = C.T_FOREST    -- walk crosses (100..101,131)
  TER[132 * 256 + 104] = C.T_FOREST   -- off the line
  -- calm pill, just fired: its next shell lands on the tank after he is home
  local st, w, inf, goal = mk(97, 131, { anger = 0, trees = 0, guns = true, heard = NOW })
  local fire = B.bss_fire_squares(w, inf, require("live_physics").context(inf, {}))
  check("fire squares: (98..101,131), not the pill or tank square",
        fire[131 * 256 + 98] and fire[131 * 256 + 101] and not fire[131 * 256 + 97]
        and not fire[131 * 256 + 102] and not fire[130 * 256 + 99])
  local c = step(st, w, inf, goal)
  check("plan for the far pill", st._bss ~= nil, st._bss)
  check("decide FARM (104,132), not (99,130)", is(c, BUILDMODE_FARM, 104, 132), fmt(c))
  -- only the forest whose walk crosses the line
  reset(true)
  TER[130 * 256 + 99] = C.T_FOREST
  st, w, inf, goal = mk(97, 131, { anger = 0, trees = 0, guns = true, heard = NOW })
  c = step(st, w, inf, goal)
  check("only (99,130): no order", c == nil, fmt(c))
  if HAS_PRINT2 then
    check("give_up why=no_safe_forest on_fire_line=1",
          LOG[#LOG]:find("give_up pad=%(102,131%) why=no_safe_forest forests=1 on_fire_line=1") ~= nil, last_log())
  end
  -- a forest on the line itself (the pill's shell stops on it): skipped
  reset(true)
  TER[132 * 256 + 99] = C.T_FOREST
  st, w, inf, goal = mk(97, 132, { anger = 1.0, trees = 0, guns = true, heard = NOW - 1 })
  fire = B.bss_fire_squares(w, inf, require("live_physics").context(inf, {}))
  check("forest the shell stops on is a fire square", fire[132 * 256 + 99] == true)
end

print("6. enemy tank near a forest")
do
  -- From the pad (102,131): (106,131) is 4 both ways; (99,129) is 5 in
  -- Manhattan but 3.61 in straight line. With C.RANGE_EUCLID off (106,131)
  -- is tried first and refused (BUILDER_KEEPOUT); with it on (99,129) is
  -- the nearer one and is taken without trying (106,131).
  local _range_euclid0 = C.RANGE_EUCLID
  local en = { { id = 3, mx = 110, my = 131 } }
  local st, w, inf, goal, c
  for _, eu in ipairs({ false, true }) do
    C.RANGE_EUCLID = eu
    local tag = eu and "[RANGE_EUCLID on] " or "[RANGE_EUCLID off] "
    reset(true)
    TER[131 * 256 + 106] = C.T_FOREST   -- 4 from the enemy at (110,131)
    TER[129 * 256 + 99] = C.T_FOREST    -- 11 away
    st, w, inf, goal = mk(101, 132, { anger = 1.0, trees = 0, enemies = en })
    c = step(st, w, inf, goal)
    check(tag .. "decide FARM (99,129), not (106,131)", is(c, BUILDMODE_FARM, 99, 129), fmt(c))
    if not eu then
      if HAS_PRINT2 then
        check(tag .. "BUILDER_KEEPOUT logged for (106,131)", (function()
          for i = 1, #LOG do if LOG[i]:find("BUILDER_KEEPOUT .*target=%(106,131%)") then return true end end
        end)(), LOG[1])
      end
    end
  end
  C.RANGE_EUCLID = _range_euclid0
  reset(true)
  TER[131 * 256 + 106] = C.T_FOREST
  st, w, inf, goal = mk(101, 132, { anger = 1.0, trees = 0, enemies = en })
  c = step(st, w, inf, goal)
  check("only (106,131): no order", c == nil, fmt(c))
  if HAS_PRINT2 then
    check("hold why=refused logged", LOG[#LOG]:find("hold pad=%(102,131%) farm why=refused tried=1") ~= nil, last_log())
  end
  check("park point kept while he waits", goal._bsc_park ~= nil)
end

print("7. builder dead")
do
  reset(true)
  TER[132 * 256 + 102] = C.T_HALFBUILD
  local st, w, inf, goal = mk(101, 132, { anger = 1.0, man = C.LGM_DEAD })
  local c = step(st, w, inf, goal)
  check("no order", c == nil, fmt(c))
  check("no sustain act", st.builder.bss == nil)
  if HAS_PRINT2 then
    check("give_up why=builder_dead", (function()
      for i = 1, #LOG do if LOG[i]:find("give_up pad=%(102,131%) why=builder_dead") then return true end end
    end)(), last_log())
  end
end

print("8. pill shell due on the wall square: hold, then sent in the gap")
do
  -- far straight calm pill (97,131): reload 100 ticks. The wall (101,131)
  -- stops its shell at the tank; the builder is on it from his arrival.
  local held, sent = {}, {}
  for k = 0, 99, 3 do
    reset(true)
    TER[131 * 256 + 101] = C.T_HALFBUILD
    local st, w, inf, goal = mk(97, 131, { anger = 0, guns = true, heard = NOW - k })
    local c = step(st, w, inf, goal)
    if c then sent[#sent + 1] = k
    elseif HAS_PRINT2
           and LOG[#LOG]:find("hold pad=%(102,131%) repair wall=%(101,131%) why=shell_due pill#15") then
      held[#held + 1] = k
    end
  end
  -- "held" is read from the hold line, so these two need print2
  if HAS_PRINT2 then
    check("some fire ticks: held (shell_due)", #held > 0, table.concat(held, ","))
  end
  check("other fire ticks: sent", #sent > 0, table.concat(sent, ","))
  if HAS_PRINT2 then
    check("every case either held or sent", #held + #sent == 34, #held + #sent)
  end
  print("    held: fired " .. table.concat(held, ",") .. " ticks ago")
  print("    sent: fired " .. table.concat(sent, ",") .. " ticks ago")
  -- just fired: next shell in 100, the trip ends first
  reset(true)
  TER[131 * 256 + 101] = C.T_HALFBUILD
  local st, w, inf, goal = mk(97, 131, { anger = 0, guns = true, heard = NOW })
  local c = step(st, w, inf, goal)
  check("just fired: sent BUILD (101,131)", is(c, BUILDMODE_BUILD, 101, 131), fmt(c))
  -- fired 90 ago: the next shell lands on the wall while he works
  reset(true)
  TER[131 * 256 + 101] = C.T_HALFBUILD
  st, w, inf, goal = mk(97, 131, { anger = 0, guns = true, heard = NOW - 90 })
  c = step(st, w, inf, goal)
  check("fired 90 ago: held", c == nil, fmt(c))
  if HAS_PRINT2 then
    check("hold names the wall square", LOG[#LOG]:find("lands %(101,131%)") ~= nil, last_log())
  end
end

print("9. knob off: old behaviour")
do
  reset(false)
  TER[132 * 256 + 102] = C.T_HALFBUILD
  local st, w, inf, goal = mk(101, 132, { anger = 1.0 })
  local c = step(st, w, inf, goal)
  check("half wall: no repair", c == nil and st.builder.bss == nil, fmt(c))
  reset(false)
  TER[131 * 256 + 105] = C.T_FOREST
  st, w, inf, goal = mk(101, 132, { anger = 1.0, trees = 0 })
  c = step(st, w, inf, goal)
  check("trees 0: no sustain harvest", st.builder.bss == nil and st._bss == nil)
  check("trees 0: no park point (old rule)", goal._bsc_park == nil)
  check("no BASE_SHIELD_SUSTAIN lines", (function()
    for i = 1, #LOG do if LOG[i]:find("BASE_SHIELD_SUSTAIN") then return false end end
    return true
  end)())
end

C.BASE_SHIELD_SUSTAIN = true
print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
