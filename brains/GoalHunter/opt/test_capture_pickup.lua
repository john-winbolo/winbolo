-- =========================================================================
-- test_capture_pickup.lua — standalone unit tests (2026-12-08) for
-- C.CAPTURE_FULL_SPEED and C.CAPTURE_PICKUP_FIRST (steering.lgm_pace_cap,
-- steering.capture_far_out).
--
-- Andrew 2026-12-08: a capture within CAPTURE_PICKUP_TILES, or with the man
-- in the tank, runs at full speed. A far capture with the man out keeps
-- driving but is paced for him (LGM_PACE_ONLY_CHASING: only while he walks
-- back and the gap grows). No meet; the builder pool may still send him.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_capture_pickup.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end
local logged = {}
package.loaded["print2"] = function(s) logged[#logged + 1] = s end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.BUILDMODE_FARM = _G.BUILDMODE_FARM or 1

local C = require("constants")
local U = require("util")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

U.ttype = function() return C.T_GRASS end

local S = require("steering")
local GRASS = C.MAN_SPEED[C.T_GRASS]

-- ── Knobs ─────────────────────────────────────────────────────────────────
print("knobs")
check("CAPTURE_FULL_SPEED on (HELM)", C.CAPTURE_FULL_SPEED == true)
check("CAPTURE_PICKUP_FIRST on (HELM)", C.CAPTURE_PICKUP_FIRST == true)
check("CAPTURE_PICKUP_TILES = 10", C.CAPTURE_PICKUP_TILES == 10, C.CAPTURE_PICKUP_TILES)
for _, p in ipairs({ "keel", "mast" }) do
  check(p .. ": CAPTURE_FULL_SPEED off", C.PRESETS[p].CAPTURE_FULL_SPEED == false)
  check(p .. ": CAPTURE_PICKUP_FIRST off", C.PRESETS[p].CAPTURE_PICKUP_FIRST == false)
end
local names = {}
for _, n in ipairs(require("pool_render").C_NAMES or {}) do names[n] = true end
check("in pool_render C_NAMES",
      names.CAPTURE_FULL_SPEED and names.CAPTURE_PICKUP_FIRST and names.CAPTURE_PICKUP_TILES)

-- ── Fixture ───────────────────────────────────────────────────────────────
local function W(m) return m * 256 + 128 end
local function new_state(disp)
  return { tick = 100, builder = {}, pf = { next_mx = -1, next_my = -1 },
           _lgm_dispatch = disp }
end
local function inf(man_wx, man_wy, tank_wx, tank_wy, extra)
  local i = { man_status = C.LGM_MOVING, man_x = man_wx, man_y = man_wy,
              tankx = tank_wx or W(30), tanky = tank_wy or W(40),
              carried_pills = 0, inboat = false }
  for k, v in pairs(extra or {}) do i[k] = v end
  return i
end
local function step(state, info, goal)
  state.tick = state.tick + 1
  return S.lgm_pace_cap(state, info, goal)
end
-- Builder out to (40,40) and back; tank at (30,40), then it drives west
-- away from him so the gap grows (a chase).
local function chase_state(goal)
  local st = new_state({ x = 40, y = 40, tick = 90 })
  for mx = 31, 40 do step(st, inf(W(mx), W(40)), goal) end
  for _ = 1, 5 do step(st, inf(W(40), W(40)), goal) end
  step(st, inf(W(40) - 64, W(40)), goal)
  step(st, inf(W(39), W(40), W(30) - 48), goal)
  return st
end
local CP = { kind = "capture_pill", mx = 60, my = 40 }   -- 30 squares: far
local CB = { kind = "capture_base", mx = 60, my = 40 }
local NP = { kind = "capture_pill", mx = 38, my = 40 }   -- 8 squares: near
local NB = { kind = "capture_base", mx = 38, my = 40 }
local AP = { kind = "attack_pill", mx = 60, my = 40 }
local CHASE = function() return inf(W(39) - 16, W(40), W(30) - 200) end

-- ── Far capture, man out: paced only while he chases back ────────────────
print("far capture, man out")
do
  for _, g in ipairs({ CP, CB }) do
    local st = chase_state(g)
    check(g.kind .. " far, chase back, gap grows: cap", step(st, CHASE(), g) == GRASS)
    check(g.kind .. " far: pace log record", st._capture_far_pace ~= nil)
  end
  -- Going out and working: no cap (ONLY_CHASING phases).
  local st = new_state({ x = 40, y = 40, tick = 90 })
  check("far, going out: no cap", step(st, inf(W(33), W(40)), CP) == nil)
  for mx = 34, 40 do step(st, inf(W(mx), W(40)), CP) end
  check("far, working on the square: no cap", step(st, inf(W(40), W(40)), CP) == nil)
  check("far, not paced: no log record", st._capture_far_pace == nil)
  -- Exempt captures stay full speed.
  for _, f in ipairs({ "sea", "reposition", "_for_take", "kill_grab" }) do
    local gx = { kind = "capture_pill", mx = 60, my = 40 }; gx[f] = true
    st = chase_state(gx)
    check(f .. " far chase: no cap", step(st, CHASE(), gx) == nil)
  end
  st = chase_state(CP); st._pt2_lock = {}
  check("finish capture lock far chase: no cap", step(st, CHASE(), CP) == nil)
  st = chase_state(CP); st.lgm_stranded = true
  check("stranded man far chase: no cap", step(st, CHASE(), CP) == nil)
  -- 10 squares is near, 11 is far (tank at (30,40)).
  local g10 = { kind = "capture_pill", mx = 40, my = 40 }
  local g11 = { kind = "capture_pill", mx = 41, my = 40 }
  check("target 10 away: not far", S.capture_far_out(new_state(), inf(W(33), W(40)), g10) == nil)
  check("target 11 away: far", S.capture_far_out(new_state(), inf(W(33), W(40)), g11) ~= nil)
end

-- ── Near capture: never paced ────────────────────────────────────────────
print("near capture")
do
  for _, g in ipairs({ NP, NB }) do
    local st = chase_state(g)
    check(g.kind .. " near, chase: no cap", step(st, CHASE(), g) == nil)
  end
  check("attack_pill chase: cap (unchanged)", step(chase_state(AP), CHASE(), AP) == GRASS)
end

-- ── Man in: full speed ───────────────────────────────────────────────────
print("man in")
do
  local st = chase_state(CP)
  step(st, CHASE(), CP)
  local i = inf(W(30), W(40)); i.man_status = C.LGM_INTANK
  check("far, man in: no cap", step(st, i, CP) == nil)
  check("man in: pace log record cleared", st._capture_far_pace == nil)
  check("man in: capture_far_out nil", S.capture_far_out(new_state(), i, CP) == nil)
end

-- ── Log lines ────────────────────────────────────────────────────────────
print("debug log")
do
  _G.BRAIN_DEBUG_MODE = true
  for k in pairs(logged) do logged[k] = nil end
  local st = chase_state(CP)
  step(st, CHASE(), CP)
  step(st, CHASE(), CP)
  local i = inf(W(30), W(40)); i.man_status = C.LGM_INTANK
  step(st, i, CP)
  _G.BRAIN_DEBUG_MODE = nil
  local starts, ends = 0, 0
  for _, l in ipairs(logged) do
    if l:find("^CAPTURE_FAR_PACE t=") then starts = starts + 1 end
    if l:find("^CAPTURE_FAR_PACE end") then ends = ends + 1 end
  end
  if HAS_PRINT2 then
    check("one start line", starts == 1, starts)
    check("one end line", ends == 1, ends)
    check("start line fields", logged[1] and logged[1]:find("goal=capture_pill target=%(60,40%) dist=") ~= nil
          and logged[1]:find("cap=") ~= nil, logged[1])
  end
end

-- ── Old rule (LGM_PACE_ONLY_CHASING off) ─────────────────────────────────
print("LGM_PACE_ONLY_CHASING off")
do
  C.LGM_PACE_ONLY_CHASING = false
  local st = new_state({ x = 40, y = 40, tick = 90 })
  check("far capture, going out: cap (old rule)", step(st, inf(W(33), W(40)), CP) == GRASS)
  st.builder.last_action = BUILDMODE_FARM
  check("far capture, farming: cap", step(st, inf(W(33), W(40)), CP) == GRASS)
  st.builder.last_action = nil
  check("near capture, going out: no cap", step(st, inf(W(33), W(40)), NP) == nil)
  C.LGM_PACE_ONLY_CHASING = true
end

-- ── Knobs off: the old behaviour ─────────────────────────────────────────
print("knobs off")
do
  C.CAPTURE_PICKUP_FIRST = false
  local st = chase_state(CP)
  check("PICKUP_FIRST off: far chase not paced (full speed)", step(st, CHASE(), CP) == nil)
  C.CAPTURE_FULL_SPEED = false
  st = chase_state(CP)
  check("both off: far chase paced (ONLY_CHASING)", step(st, CHASE(), CP) == GRASS)
  st = chase_state(NP)
  check("both off: near chase paced (ONLY_CHASING)", step(st, CHASE(), NP) == GRASS)
  C.LGM_PACE_ONLY_CHASING = false
  st = new_state({ x = 40, y = 40, tick = 90 })
  check("both off, old rule: far capture not paced", step(st, inf(W(33), W(40)), CP) == nil)
  local kp = C.LGM_PACE_WITH_PILLS
  C.LGM_PACE_WITH_PILLS = true
  check("both off, old rule, pill aboard: paced",
        step(st, inf(W(33), W(40), nil, nil, { carried_pills = 1 }), CP) == GRASS)
  C.LGM_PACE_WITH_PILLS = kp
  C.LGM_PACE_ONLY_CHASING = true
  check("both off: no pace log record", st._capture_far_pace == nil)
  C.CAPTURE_FULL_SPEED = true
  C.CAPTURE_PICKUP_FIRST = true
end

-- ── Meet removed ─────────────────────────────────────────────────────────
print("no meet")
do
  check("capture_pickup_goal gone", S.capture_pickup_goal == nil)
  local f = io.open("steering.lua", "r"); local src = f:read("*a"); f:close()
  -- e77ae2679 (Dec 14) split the line: "local keys, taps" then, when
  -- dead_support does not steer, "keys, taps = steer_core(..., goal)".
  check("steer drives the goal as given",
        src:find("keys, taps = steer_core(state, world, info, goal)", 1, true) ~= nil)
  f = io.open("init.lua", "r"); src = f:read("*a"); f:close()
  check("no _capture_pickup stuck line", src:find("_capture_pickup", 1, true) == nil)
end

-- ── Builder: far capture keeps the old modes (sends allowed) ─────────────
print("builder: far capture, old modes")
do
  _G.cpf_estimate_tank_travel_ticks = _G.cpf_estimate_tank_travel_ticks
                                      or function() return 50 end
  _G.KIND_NORMAL = _G.KIND_NORMAL or 0
  local danger = require("danger")
  local B  = require("builder")
  local BP = require("builder_pool")
  danger.tank_fire_age = function() return nil, nil end
  check("builder.capture_far gone", B.capture_far == nil)
  local function bi(mx, my)
    return { tankx = W(mx), tanky = W(my), carried_pills = 0,
             man_status = C.LGM_INTANK, inboat = false, armour = 40,
             shells = 40, trees = 12, mines = 0, player_number = 0 }
  end
  local function run(goal)
    local st = { tick = 10577, builder = {}, goal = goal }
    local w = { pills = {}, bases = {}, pill_at = {} }
    local i = bi(100, 100)
    B.set_mode(st, w, i, goal)
    local ok, why = BP.eligibility(st, w, i, st.tick)
    return st.builder.mode, ok, why
  end
  -- Tank at (100,100).
  local m, ok, why = run({ kind = "capture_pill", mx = 130, my = 100 })
  check("far capture_pill: opportunistic", m == "opportunistic", m)
  check("far capture_pill: pool eligible", ok == true, why)
  m, ok, why = run({ kind = "capture_base", mx = 100, my = 130 })
  check("far capture_base: opportunistic", m == "opportunistic", m)
  check("far capture_base: pool eligible", ok == true, why)
  local i = bi(100, 100); i.carried_pills = 1
  local st = { tick = 10577, builder = {}, goal = { kind = "capture_pill", mx = 130, my = 100 },
               _place_resume = { mx = 101, my = 101 } }
  B.set_mode(st, { pills = {}, bases = {}, pill_at = {} }, i, st.goal)
  check("far capture: harvest resume goes", st.builder.place_resume == true, st.builder.mode)
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
