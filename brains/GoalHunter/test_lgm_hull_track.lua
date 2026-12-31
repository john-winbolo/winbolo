-- =========================================================================
-- test_lgm_hull_track.lua — standalone unit tests (2026-12-05) for
-- C.LGM_SHELL_HULL_TRACK: danger.lgm_certain_death tests our hull where the
-- c-sim drives the tank on its nav path (danger.our_track), not where it
-- stands now.
--
-- The case is shakedown BCB bot0, brain tick 801 (debug session
-- 20261205_115959_1_shakedown_bcb, player0 jsonl): tank at (29837, 36815)
-- driving south, builder sent to farm (117,144), pill shell #33791 at
-- (29922, 36441), angle 131, life 13. The tank and builder positions below
-- are the ones the jsonl records for ticks 802..814. The shell hit the hull
-- at tick 814 (+13) and the blast killed the builder.
--
-- No engine: the c-sim is stubbed (wsim_*), and its track is the recorded
-- one (or a frozen one). The builder's walk is the recorded walk.
--
-- Section 8 is the peer-review case for the real-speed c-sim option
-- (wsim_set_real_speed): a tank standing still on road, a pill shell that
-- reaches the hull area in 8 ticks next to the builder's exit. The stub
-- there does not run the C sim: it computes the track with the same model
-- as brain_worldsim.c (tank.c tankAccel + the tankMoveUnified residual
-- move), hand-checked below, and the C unit test wsim_real_speed checks
-- the C sim itself against the same numbers.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_lgm_hull_track.lua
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
if not math.atan2 then math.atan2 = function(y, x) return math.atan(y, x) end end

-- brain.h values.
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE, _G.OBJECT_NEUTRAL = 1, 2
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.KIND_NORMAL = 0

-- Grass everywhere.
_G.get_terrain = function() return 7 end

-- The builder's recorded walk to (117,144): ticks 802..809, then he works
-- on that square (LGM_BUILD_TIME), so the walk is these 8 steps.
local BWALK = {
  29856, 36832, 29872, 36848, 29888, 36848, 29888, 36864,
  29904, 36864, 29920, 36880, 29936, 36880, 29952, 36896,
}
local WALKSTEPS = BWALK
_G.cpf_lgm_walk_path_wu = function(sx, sy, dx, dy, bx, by, maxt, stuck, out)
  local n = #WALKSTEPS / 2
  for i = 1, #WALKSTEPS do out[i] = WALKSTEPS[i] end
  return n
end

-- Our tank, recorded at ticks 802..815 (sim ticks 1..14).
local TANK_X, TANK_Y = 29837, 36815
local MOVING = {
  29837, 36823, 29837, 36831, 29837, 36839, 29837, 36848, 29837, 36857,
  29837, 36866, 29837, 36875, 29837, 36885, 29837, 36895, 29837, 36905,
  29837, 36915, 29837, 36926, 29837, 36937, 29838, 36979,
}
local FROZEN = {}
for t = 1, 14 do FROZEN[2 * t - 1], FROZEN[2 * t] = TANK_X, TANK_Y end

-- c-sim stubs: count the runs, keep the path, give FAKE as the track.
-- FAKE == "model": the run computes the track (see model_track).
local FAKE = MOVING
local RUNS, PATH = 0, nil
local REAL, REAL_CALLS, REAL_AT_RUN = false, {}, nil
local OURS = nil        -- { wx, wy, speed } from wsim_add_tank
local MODEL = {}
-- The classic top speeds the c-sim loads (bolo_map.h MAP_SPEED_T*), by
-- terrain: building 0, road 16, forest 6, grass 12.
local TOP = { [0] = 0, [4] = 16, [5] = 6, [7] = 12 }
local function top_at(wx, wy)
  return TOP[get_terrain(math.floor(wx / 256), math.floor(wy / 256))] or 0
end

-- The c-sim's drive of our tank on PATH over `ticks` ticks, as
-- brainWorldSimRun moves it: toward each waypoint centre, a step of `move`
-- WU truncated per axis, snapping onto the waypoint when move >= the
-- distance. The cap is the top speed of the square under the tank at the
-- start of the tick. Old model: move = that cap every tick. Real speed:
-- speed starts at info.speed / 4, goes up 0.25 per tick to the cap (down
-- 0.25 while above it), floor(speed) adds to a residual and the tank moves
-- the residual once it reaches 6; a step onto a top-speed-0 square is not
-- taken.
local function trunc(v) return v < 0 and math.ceil(v) or math.floor(v) end
local function model_track(real, ticks)
  local x, y = OURS[1], OURS[2]
  local spd, resid = OURS[3] / 4, 0
  local wi = 1
  local n = 0
  for t = 1, ticks do
    if PATH and wi <= #PATH / 2 then
      local dxw = PATH[2 * wi - 1] * 256 + 128
      local dyw = PATH[2 * wi] * 256 + 128
      local cap = top_at(x, y)
      local move = cap
      local dx, dy = dxw - x, dyw - y
      local dist = math.sqrt(dx * dx + dy * dy)
      if real then
        if spd > cap then spd = math.max(0, spd - 0.25)
        elseif spd < cap then spd = math.min(cap, spd + 0.25) end
        resid = resid + math.floor(spd)
        if resid >= 6 then move = resid; resid = 0 else move = 0 end
        if move > 0 then
          local nx = (move >= dist) and dxw or x + trunc(dx * move / dist)
          local ny = (move >= dist) and dyw or y + trunc(dy * move / dist)
          if top_at(nx, ny) <= 0 then move = 0 end
        end
      end
      if move >= dist then
        x, y = dxw, dyw
        wi = wi + 1
      else
        x = x + trunc(dx * move / dist)
        y = y + trunc(dy * move / dist)
      end
    end
    n = n + 1
    MODEL[2 * n - 1], MODEL[2 * n] = x, y
  end
  for i = 2 * n + 1, #MODEL do MODEL[i] = nil end
  return n
end

_G.wsim_clear = function() REAL = false end
_G.wsim_add_pill = function() end
_G.wsim_add_tank = function(wx, wy, dir, speed, is_ours)
  if is_ours then OURS = { wx, wy, speed or 0 } end
end
_G.wsim_set_path = function(p) PATH = p end
_G.wsim_set_real_speed = function(on, acc, dec, mm)
  REAL = on and true or false
  REAL_CALLS[#REAL_CALLS + 1] = { on = REAL, acc = acc, dec = dec, mm = mm }
end
local REAL_STUB = _G.wsim_set_real_speed
_G.wsim_run = function(max)
  RUNS = RUNS + 1
  REAL_AT_RUN = REAL
  if FAKE == "model" then model_track(REAL, max or 64) end
  return {}
end
_G.wsim_our_track = function(max, out)
  out = out or {}
  local src = (FAKE == "model") and MODEL or FAKE
  local n = math.min(max, #src / 2)
  for i = 1, 2 * n do out[i] = src[i] end
  return n, out
end

local C      = require("constants")
local danger = require("danger")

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

-- The tick 801 world. The nav chain is the PF_PATH of tick 800.
local CHAIN = { 116, 143, 116, 144, 117, 145, 118, 145, 119, 144, 120, 143,
                121, 143, 122, 143, 123, 143, 124, 142, 124, 141, 124, 140,
                125, 139 }
local state = { tick = 801, pf = { path_chain = CHAIN } }
local world = { pills = {}, pill_at = {}, base_at = {} }
local function shell(x, y, owner, life)
  return { type = OBJECT_SHOT, x = x, y = y, angle = 131, owner = owner,
           life = life, idnum = 131 * 256 + owner, info = OBJECT_NEUTRAL }
end
local info = { tankx = TANK_X, tanky = TANK_Y, player_number = 0,
               inboat = false, objects = { shell(29922, 36441, 255, 13) } }

local function fresh(tick, fake)
  state.tick = tick
  FAKE = fake
  RUNS, PATH = 0, nil
  for i = #LOG, 1, -1 do LOG[i] = nil end
  danger.reset_track()
  danger.set_track_state(state)
end

C.BUILDER_CERTAIN_DEATH_REWIND_MAX = 13

print("1. knob values")
check("LGM_SHELL_HULL_TRACK is on", C.LGM_SHELL_HULL_TRACK == true)
check("PRESETS.mast turns it off", C.PRESETS.mast.LGM_SHELL_HULL_TRACK == false)
check("PRESETS.keel turns it off", C.PRESETS.keel.LGM_SHELL_HULL_TRACK == false)
check("near test is 3 squares", C.LGM_SHELL_HULL_TRACK_NEAR_WU == 768)

print("2. tick 801, knob off: the tank stands still (the old answer)")
C.LGM_SHELL_HULL_TRACK = false
fresh(801, MOVING)
local h = danger.lgm_certain_death(world, info, 117, 144)
check("no kill: hull hit at +9 far from the builder", h == nil, h and h.how)
check("  no c-sim run", RUNS == 0, RUNS)

print("3. tick 801, knob on, frozen track: no kill")
C.LGM_SHELL_HULL_TRACK = true
fresh(801, FROZEN)
h = danger.lgm_certain_death(world, info, 117, 144)
check("no kill with a frozen track", h == nil, h and h.how)
check("  one c-sim run", RUNS == 1, RUNS)

print("4. tick 801, knob on, moving track: the send is held")
fresh(801, MOVING)
h = danger.lgm_certain_death(world, info, 117, 144)
check("certain death", h ~= nil)
check("  ends on our hull", h and h.how == "tank", h and h.how)
check("  at +13 (tick 814, as in the game)", h and h.t == 13, h and h.t)
check("  tracked", h and h.tracked == true)
check("  shell id 33791", h and h.shell_id == 33791, h and h.shell_id)
check("  hull point (29837,36937)", h and h.hull_x == 29837 and h.hull_y == 36937,
      h and string.format("(%s,%s)", tostring(h.hull_x), tostring(h.hull_y)))
check("  builder on (117,144) at (29952,36896)", h and h.lx == 29952 and h.ly == 36896,
      h and string.format("(%s,%s)", tostring(h.lx), tostring(h.ly)))
check("  one c-sim run", RUNS == 1, RUNS)
local line = LOG[#LOG] or ""
if HAS_PRINT2 then
  check("  LGM_HULL_TRACK log line", line:find("LGM_HULL_TRACK t=801", 1, true) ~= nil, line)
  check("  names the shell, end tick, hull and builder",
        line:find("shell=#33791", 1, true) and line:find("end=+13t tank", 1, true)
        and line:find("hull=(29837,36937)", 1, true)
        and line:find("builder=(29952,36896)", 1, true), line)
end
print("    " .. line)
-- The sim drives from the square after the tank's own.
check("  sim path starts at (116,144)", PATH and PATH[1] == 116 and PATH[2] == 144,
      PATH and string.format("(%s,%s)", tostring(PATH[1]), tostring(PATH[2])))
check("  sim path keeps the chain order", PATH and PATH[3] == 117 and PATH[4] == 145)

print("5. one run per tick")
h = danger.lgm_certain_death(world, info, 117, 144)
check("second call, same tick: still held", h ~= nil and h.how == "tank")
check("  no second run", RUNS == 1, RUNS)
state.tick = 802
danger.lgm_certain_death(world, info, 117, 144)
check("next tick runs again", RUNS == 2, RUNS)

print("6. the shell ends far from the builder: the send goes ahead")
-- Life 5: it expires on tick 6 at about (29910, 36632); the tank is not
-- reached and the builder is at (29920, 36880), 248 away.
fresh(801, MOVING)
info.objects = { shell(29922, 36441, 255, 5) }
h = danger.lgm_certain_death(world, info, 117, 144)
check("no kill", h == nil, h and h.how)
check("  the track ran (shell near)", RUNS == 1, RUNS)

print("7. no c-sim run when it is not needed")
-- A shell 12 squares east, flying south: its path never comes near.
fresh(801, MOVING)
info.objects = { shell(29922 + 3072, 36441, 255, 13) }
h = danger.lgm_certain_death(world, info, 117, 144)
check("far shell: no kill", h == nil)
check("  no c-sim run", RUNS == 0, RUNS)
-- Our own shell near the tank does not hit our hull.
fresh(801, MOVING)
info.objects = { shell(29922, 36441, 0, 13) }
danger.lgm_certain_death(world, info, 117, 144)
check("our own shell: no c-sim run", RUNS == 0, RUNS)
-- No nav chain: the tank stands still.
fresh(801, MOVING)
state.pf.path_chain = nil
info.objects = { shell(29922, 36441, 255, 13) }
h = danger.lgm_certain_death(world, info, 117, 144)
check("no chain: no run, frozen answer (no kill)", h == nil and RUNS == 0, RUNS)
state.pf.path_chain = CHAIN
-- A chain the tank has left (more than 2 squares away): frozen.
fresh(801, MOVING)
state.pf.path_chain = { 130, 130, 131, 130 }
h = danger.lgm_certain_death(world, info, 117, 144)
check("stale chain: no run, frozen answer (no kill)", h == nil and RUNS == 0, RUNS)
state.pf.path_chain = CHAIN

print("8. still tank on road, pill shell at the hull in 8 ticks (real speed)")
do
  -- Tank on road (120,140) at speed 0, nav chain due west. A pill shell
  -- 350 WU north flying south (angle 128, 32 WU a tick, life 20). The
  -- builder steps out north-east toward (120,139) and stands at
  -- (X+24, Y-48) from tick 3.
  --
  -- Hand-computed real-speed track (accel 0.25, cap 16, min move 6):
  --   tick      1    2    3    4    5    6    7    8
  --   speed   .25  .50  .75  1.0 1.25 1.50 1.75  2.0
  --   floor     0    0    0    1    1    1    1    2
  --   residual  0    0    0    1    2    3    4  6 -> moves 6
  -- so the hull is at X for ticks 1..7 and at X-6 on tick 8.
  -- The shell is at Y-350+32t: on tick 8 at (X, Y-94), 94.2 WU from the
  -- hull (X-6, Y) < 112: it lands on the hull. Tick 7 is 126 WU: no hit.
  -- The blast at (X, Y-94) is 52 WU from the builder: certain death.
  -- The old model drives 16 WU a tick: the hull is at X-128 on tick 8
  -- (158 WU from the shell) and the shell flies past: no hit, builder sent.
  local X, Y = 120 * 256 + 128, 140 * 256 + 128
  local saved_terrain = _G.get_terrain
  _G.get_terrain = function() return 4 end   -- road
  local chain = {}
  for i = 0, 8 do chain[#chain + 1] = 120 - i; chain[#chain + 1] = 140 end
  local saved_chain = state.pf.path_chain
  state.pf.path_chain = chain
  WALKSTEPS = { X + 8, Y - 16, X + 16, Y - 32, X + 24, Y - 48 }
  local info8 = { tankx = X, tanky = Y, speed = 0, player_number = 0,
                  inboat = false,
                  rules = { tank_accel_rate = 0.25, tank_decel_rate = 0.25,
                            tank_min_move = 6 },
                  mods = { accel = 100 },
                  objects = { { type = OBJECT_SHOT, x = X, y = Y - 350,
                                angle = 128, owner = 255, life = 20,
                                idnum = 128 * 256 + 255,
                                info = OBJECT_NEUTRAL } } }

  fresh(900, "model")
  REAL_CALLS = {}
  h = danger.lgm_certain_death(world, info8, 120, 139)
  check("real speed: certain death", h ~= nil, h and h.how)
  check("  ends on our hull", h and h.how == "tank", h and h.how)
  check("  at +8", h and h.t == 8, h and h.t)
  check("  hull point (X-6, Y)", h and h.hull_x == X - 6 and h.hull_y == Y,
        h and string.format("(%s,%s)", tostring(h.hull_x), tostring(h.hull_y)))
  check("  track ticks 1..7 at X", MODEL[1] == X and MODEL[13] == X and MODEL[14] == Y,
        string.format("%s %s", tostring(MODEL[1]), tostring(MODEL[13])))
  check("  real speed was on for the run", REAL_AT_RUN == true, REAL_AT_RUN)
  check("  turned on with the classic rates",
        REAL_CALLS[1] and REAL_CALLS[1].on and REAL_CALLS[1].acc == 0.25
        and REAL_CALLS[1].dec == 0.25 and REAL_CALLS[1].mm == 6)
  check("  turned off after the run",
        #REAL_CALLS == 2 and REAL_CALLS[2].on == false and REAL == false, #REAL_CALLS)

  -- The accel modifier scales both rates, as tankAccel does.
  fresh(901, "model")
  REAL_CALLS = {}
  info8.mods.accel = 50
  danger.lgm_certain_death(world, info8, 120, 139)
  check("  accel 50%: rates 0.125",
        REAL_CALLS[1] and REAL_CALLS[1].acc == 0.125 and REAL_CALLS[1].dec == 0.125)
  info8.mods.accel = 100

  -- The old model (an exe without wsim_set_real_speed): the bug.
  _G.wsim_set_real_speed = nil
  fresh(902, "model")
  h = danger.lgm_certain_death(world, info8, 120, 139)
  check("old model: no kill (hull 16 WU/tick away)", h == nil, h and h.how)
  check("  old track tick 8 at X-128", MODEL[15] == X - 128, MODEL[15])
  _G.wsim_set_real_speed = REAL_STUB

  -- At full speed the real model is the old one: 16 WU every tick.
  fresh(903, "model")
  info8.speed = 64
  danger.lgm_certain_death(world, info8, 120, 139)
  local same = true
  for t = 1, 8 do
    if MODEL[2 * t - 1] ~= X - 16 * t or MODEL[2 * t] ~= Y then same = false end
  end
  check("full speed: 16 WU every tick, as before", same)

  _G.get_terrain = saved_terrain
  state.pf.path_chain = saved_chain
  WALKSTEPS = BWALK
end

print("9. forest on the path changes the hull hit tick (real speed)")
do
  -- Tank at full road speed (16 WU/tick, info.speed 64) on road (120,140),
  -- driving west on row 140. A pill shell chases it from 338 WU behind
  -- (angle 192, west, 32 WU a tick), so the gap closes 16 a tick plus
  -- whatever the tank loses.
  --   All road: gap = 338 - 16t: 114 on tick 14, 98 on tick 15 -> the
  --   shell lands on the hull on tick 15, at (X-142, Y).
  --   Forest on row 140 west of square 120: after tick 8 the tank is on
  --   X-128, still road square 120; tick 9 (16) puts it on forest X-144.
  --   From tick 10 it moves 15, 15, 15, 15, 14 (speed 15.75 down 0.25 a
  --   tick toward forest's 6; the C test wsim_real_speed checks the same
  --   steps). It loses 1, 1, 1, 1, 2 on ticks 10..14: gap 126 on tick 13,
  --   108 on tick 14 -> it lands on tick 14 with the hull on X-218, the
  --   shell at (X-110, Y), still over road square 120.
  -- The builder stands at (X-126, Y-64), 66 WU from both blasts.
  local X, Y = 120 * 256 + 128, 140 * 256 + 128
  local saved_terrain = _G.get_terrain
  local saved_chain = state.pf.path_chain
  local chain = {}
  for i = 0, 8 do chain[#chain + 1] = 120 - i; chain[#chain + 1] = 140 end
  state.pf.path_chain = chain
  WALKSTEPS = { X - 126, Y - 64 }
  local info9 = { tankx = X, tanky = Y, speed = 64, player_number = 0,
                  inboat = false, rules = {}, mods = { accel = 100 },
                  objects = { { type = OBJECT_SHOT, x = X + 338, y = Y,
                                angle = 192, owner = 255, life = 40,
                                idnum = 192 * 256 + 255,
                                info = OBJECT_NEUTRAL } } }

  _G.get_terrain = function() return 4 end
  fresh(950, "model")
  local hr = danger.lgm_certain_death(world, info9, 119, 139)
  check("all road: lands on the hull", hr and hr.how == "tank", hr and hr.how)
  check("  on tick 15", hr and hr.t == 15, hr and hr.t)
  check("  hull at (X-240, Y)", hr and hr.hull_x == X - 240, hr and hr.hull_x)

  _G.get_terrain = function(mx, my)
    if my == 140 and mx < 120 then return 5 end
    return 4
  end
  fresh(951, "model")
  local hf = danger.lgm_certain_death(world, info9, 119, 139)
  check("forest: lands on the hull", hf and hf.how == "tank", hf and hf.how)
  check("  on tick 14, one tick sooner", hf and hf.t == 14, hf and hf.t)
  check("  hull at (X-218, Y)", hf and hf.hull_x == X - 218, hf and hf.hull_x)
  check("  track ticks 9..14: 16,15,15,15,15,14",
        MODEL[17] == X - 144 and MODEL[19] == X - 159 and MODEL[21] == X - 174
        and MODEL[23] == X - 189 and MODEL[25] == X - 204 and MODEL[27] == X - 218,
        string.format("%s %s", tostring(MODEL[17] and MODEL[17] - X),
                      tostring(MODEL[27] and MODEL[27] - X)))

  _G.get_terrain = saved_terrain
  state.pf.path_chain = saved_chain
  WALKSTEPS = BWALK
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
