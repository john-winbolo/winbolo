-- =========================================================================
-- test_fast_setup_builder_safe.lua -- standalone unit tests (2026-12-06) for
-- C.PT2_FAST_SETUP_BUILDER_SAFE (Andrew: "bot kills its own builder from a
-- pill take, sloppy"). Debug session 20261205_233341_1_shakedown_oil bot0
-- t=9427..9555: a background wall sent the builder onto pill #15's line to
-- the tank during the fast setup run; #15's shell killed him at 9555.
--   * the knob is on by default and off in PRESETS.keel and PRESETS.mast
--   * fast setup's run fire: builder out on a wall on the shell row = no
--     fire (logged once as "fs_fire", the fire timer not started);
--     builder home = fire; knob off = fire (the old result)
--   * builder.set_mode: no background wall while fast setup runs (logged
--     once); with no fast setup the safe wall goes out; knob off = it goes
--     out during fast setup too (the old result)
-- Fixture as test_pt2_attack.lua's builder-safety tests: tank (30.5,40.5),
-- hostile pill at (36,40), the take's target pill is that pill.
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_fast_setup_builder_safe.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end

if math.atan2 then
  local _atan1, _atan2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _atan1(y) else return _atan2(y, x) end end
end

local C   = require("constants")
C.PT2_EVALUATOR = "old"
local U   = require("util")
local cpf = require("cpathfinder")
local PC  = require("pill_cover")
local SH  = require("shadow")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

-- ── The map and the engine stand-ins (test_pt2_attack.lua's) ─────────────
local terrain = {}
local function sq(mx, my) return my * 256 + mx end
U.ttype      = function(mx, my) return terrain[sq(mx, my)] or C.T_GRASS end
U.ttype_peek = U.ttype
U.base_tile_stops_tank_shell = function() return false end
cpf.SHOT_TANK = cpf.SHOT_TANK or 0
cpf.SHOT_PILL = cpf.SHOT_PILL or 1
cpf.lgm_travel_ticks_map = function(omx, omy, mx, my)
  local tt = U.ttype(mx, my)
  if U.is_water(tt) then return -1 end
  return 10
end
local _pts = {}
cpf.simulate_shot = function(ox, oy, tx, ty, kind)
  ox, oy = math.floor(ox + 0.5), math.floor(oy + 0.5)
  tx, ty = math.floor(tx + 0.5), math.floor(ty + 0.5)
  local angle, len
  if kind == cpf.SHOT_PILL then angle, len = SH.calc_angle(ox, oy, tx, ty), SH.PILL_FIRE_LEN
  else angle, len = SH.tank_angle(ox, oy, tx, ty), SH.TANK_FIRE_LEN end
  local out, last = {}, -1
  local function add(x, y)
    local mx, my = math.floor(x / 256), math.floor(y / 256)
    local k = sq(mx, my)
    if k ~= last then last = k; out[#out + 1] = { mx = mx, my = my } end
  end
  add(ox, oy)
  local xa, ya = SH.calc_distance(angle, SH.SHELL_SPEED)
  add(ox + SH.SHELL_START_ADD * xa, oy + SH.SHELL_START_ADD * ya)
  local pts, n = SH.shell_points(ox, oy, angle, len, _pts)
  for t = 1, n do add(pts[2 * t - 1], pts[2 * t]) end
  return out
end
cpf.KIND_NORMAL = cpf.KIND_NORMAL or 0
cpf.dijkstra_lookup_by_kind = function() return 10 end
cpf.estimate_cost = function() return 1e9 end

local lines = {}
package.loaded["print2"] = setmetatable({}, { __call = function(_, s) lines[#lines + 1] = s end })
local function count_lines(pat)
  local n = 0
  for _, s in ipairs(lines) do if s:find(pat) then n = n + 1 end end
  return n
end

local PA = require("pt2_attack")
local FS = require("fast_setup")

-- ── Knob ──────────────────────────────────────────────────────────────────
print("knob")
check("on by default", C.PT2_FAST_SETUP_BUILDER_SAFE == true, C.PT2_FAST_SETUP_BUILDER_SAFE)
check("keel off", C.PRESETS.keel.PT2_FAST_SETUP_BUILDER_SAFE == false,
      C.PRESETS.keel.PT2_FAST_SETUP_BUILDER_SAFE)
check("mast off", C.PRESETS.mast.PT2_FAST_SETUP_BUILDER_SAFE == false,
      C.PRESETS.mast.PT2_FAST_SETUP_BUILDER_SAFE)
local in_names = false
for _, n in ipairs(require("pool_render").C_NAMES or {}) do
  if n == "PT2_FAST_SETUP_BUILDER_SAFE" then in_names = true end
end
check("in pool_render C_NAMES", in_names)

-- ── The fixture ──────────────────────────────────────────────────────────
local saved_cover = PC.slot_cover_shots
PC.slot_cover_shots = function() return 0 end
local H = { mx = 36, my = 40, health = 8, owner = "hostile", anger = 0, anger_tick = 0 }
local world = { pills = { [5] = H }, pill_at = { [sq(36, 40)] = { { id = 5, pill = H } } } }
local TX, TY = 30 * 256 + 128, 40 * 256 + 128
local function inf(out)
  local i = { armour = 40, tankx = TX, tanky = TY, tank_angle = 64, direction = 64,
              speed = 0, gunrange = C.GUNSIGHT_MAX, shells = 20,
              man_status = C.LGM_INTANK, player_number = 0, objects = {} }
  if out then
    i.man_status = C.LGM_MOVING
    i.man_x, i.man_y = 32 * 256 + 128, 40 * 256 + 128
  end
  return i
end
-- fast setup in its turn phase, facing the pill (east), the shot test passed
local function fs_goal()
  return { kind = "attack_pill", mx = 36, my = 40, target_id = 5,
           substate = "in_range_position",
           _pt2 = { start = { ok = true, pills = {}, cx = 30.5, cy = 40.5 } },
           _fs = { phase = "turn", fire_ok = true, fx = TX + 512, fy = TY, ux = 1, uy = 0,
                   apx = 36 * 256 + 128, apy = TY, D = 64 } }
end
local function out_state()
  return { tick = 1000,
           _wall_shield_dispatch = { tick = 990, wx = 33, wy = 40, action = "BUILD" } }
end

local K_START, K_FS = C.PT2_START_BUILDER_SAFE, C.PT2_FAST_SETUP_BUILDER_SAFE
C.PT2_START_BUILDER_SAFE = true
C.PT2_FAST_SETUP_BUILDER_SAFE = true

-- ── Fast setup's run fire ────────────────────────────────────────────────
print("fast setup fire")
do
  -- He walks out from (32,40) to the wall (33,40) on the pill's shell row.
  local state, goal = out_state(), fs_goal()
  local _, _, fire = FS.steer(state, world, inf(true), goal)
  check("builder out on the shell row: no fire", fire == false, fire)
  check("held shot: the fire timer is not started", state._last_fire_tick == nil,
        state._last_fire_tick)
  check("held shot: not counted", (goal._fs.shots or 0) == 0, goal._fs.shots)
  check("logged as fs_fire",
        goal._pt2_bsafe_fs ~= nil and goal._pt2_bsafe_fs:find("^fs_fire|5:33:40") ~= nil,
        goal._pt2_bsafe_fs)
  local n0 = count_lines("fs_fire builder unsafe")
  state.tick = 1001
  FS.steer(state, world, inf(true), goal)
  if HAS_PRINT2 then
    check("logged once per change", count_lines("fs_fire builder unsafe") == n0 and n0 == 1,
          count_lines("fs_fire builder unsafe"))
  end

  -- He is home (in the tank): the run fires.
  state, goal = out_state(), fs_goal()
  _, _, fire = FS.steer(state, world, inf(false), goal)
  check("builder home: fire", fire == true, fire)
  check("builder home: counted", goal._fs.shots == 1, goal._fs.shots)

  -- Knob off: the old result, the run fires with him out.
  C.PT2_FAST_SETUP_BUILDER_SAFE = false
  state, goal = out_state(), fs_goal()
  _, _, fire = FS.steer(state, world, inf(true), goal)
  check("knob off: fire with the builder out (the old result)", fire == true, fire)
  C.PT2_FAST_SETUP_BUILDER_SAFE = true
end

-- ── Background walls during fast setup ──────────────────────────────────
print("background walls")
do
  local B = require("builder")
  -- (31,42) is off the shell row: bg_trip_ok sends it.
  local function bg_goal(with_fs)
    local g = fs_goal()
    if not with_fs then g._fs = nil end
    g._pt2_bg = { walls = { { mx = 31, my = 42 } }, go = true }
    return g
  end
  local state = { builder = {}, tick = 1000 }
  local goal = bg_goal(false)
  B.set_mode(state, world, inf(false), goal)
  check("no fast setup: the safe background wall goes out",
        state.builder.mode == "wall_shield" and state.builder.bg_wall == true
        and state.builder.wall_target and state.builder.wall_target.mx == 31, state.builder.mode)

  state = { builder = {}, tick = 1000 }
  goal = bg_goal(true)
  B.set_mode(state, world, inf(false), goal)
  check("fast setup runs: he stays in", state.builder.mode == "suppressed", state.builder.mode)
  if HAS_PRINT2 then
    check("logged", count_lines("bg_wall=%(31,42%) fast setup phase=turn %-> hold") == 1,
          count_lines("bg_wall=%(31,42%) fast setup phase=turn %-> hold"))
  end
  state.tick = 1001
  B.set_mode(state, world, inf(false), goal)
  if HAS_PRINT2 then
    check("logged once per change", count_lines("fast setup phase=turn %-> hold") == 1,
          count_lines("fast setup phase=turn %-> hold"))
  end
  goal._fs = nil
  B.set_mode(state, world, inf(false), goal)
  check("fast setup over: the wall goes out", state.builder.mode == "wall_shield",
        state.builder.mode)
  state = { builder = {}, tick = 1000 }
  goal = bg_goal(true)
  goal.substate = "charge"
  B.set_mode(state, world, inf(false), goal)
  check("a stale _fs outside in_range_position: the wall goes out",
        state.builder.mode == "wall_shield", state.builder.mode)

  C.PT2_FAST_SETUP_BUILDER_SAFE = false
  state = { builder = {}, tick = 1000 }
  goal = bg_goal(true)
  B.set_mode(state, world, inf(false), goal)
  check("knob off: the wall goes out during fast setup (the old result)",
        state.builder.mode == "wall_shield", state.builder.mode)
  C.PT2_FAST_SETUP_BUILDER_SAFE = true
end

C.PT2_START_BUILDER_SAFE, C.PT2_FAST_SETUP_BUILDER_SAFE = K_START, K_FS
PC.slot_cover_shots = saved_cover

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
