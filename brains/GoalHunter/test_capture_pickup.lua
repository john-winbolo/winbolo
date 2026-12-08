-- =========================================================================
-- test_capture_pickup.lua — standalone unit tests (2026-12-08) for
-- C.CAPTURE_FULL_SPEED (steering.lgm_pace_cap) and C.CAPTURE_PICKUP_FIRST
-- (steering.capture_pickup_goal).
--
-- Andrew: capture trips run at full speed, even while the man chases the
-- tank home. A far capture (more than CAPTURE_PICKUP_TILES) with the man out
-- picks him up first; a near one goes now; man in the tank: no change.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_capture_pickup.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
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
local CP = { kind = "capture_pill", mx = 60, my = 40 }
local CB = { kind = "capture_base", mx = 60, my = 40 }
local AP = { kind = "attack_pill", mx = 60, my = 40 }

-- ── CAPTURE_FULL_SPEED ────────────────────────────────────────────────────
print("full speed: knob on")
do
  local st = chase_state(CP)
  check("capture_pill in a chase: no cap", step(st, inf(W(39) - 16, W(40), W(30) - 200), CP) == nil)
  st = chase_state(CB)
  check("capture_base in a chase: no cap", step(st, inf(W(39) - 16, W(40), W(30) - 200), CB) == nil)
  st = chase_state(AP)
  check("attack_pill in a chase: cap (unchanged)",
        step(st, inf(W(39) - 16, W(40), W(30) - 200), AP) == GRASS)
  st = chase_state(CP)
  check("capture: chase record still kept", st._lgm_chase and st._lgm_chase.back == true)
  -- Old rule (ONLY_CHASING off) with pills aboard paced a capture; not now.
  C.LGM_PACE_ONLY_CHASING = false
  st = new_state({ x = 40, y = 40, tick = 90 })
  check("old rule, pill aboard, capture: no cap",
        step(st, inf(W(33), W(40), nil, nil, { carried_pills = 1 }), CP) == nil)
  C.LGM_PACE_ONLY_CHASING = true
  -- Boat full stop is kept.
  st = new_state({ x = 40, y = 40, tick = 90 })
  st.builder.lgm_nearby = true
  check("boat, builder nearby: full stop (0)",
        step(st, inf(W(31), W(40), nil, nil, { inboat = true }), CP) == 0)
end

print("full speed: knob off (old pacing)")
do
  C.CAPTURE_FULL_SPEED = false
  local st = chase_state(CP)
  check("capture_pill in a chase: cap", step(st, inf(W(39) - 16, W(40), W(30) - 200), CP) == GRASS)
  C.LGM_PACE_ONLY_CHASING = false
  local kp = C.LGM_PACE_WITH_PILLS
  C.LGM_PACE_WITH_PILLS = true
  st = new_state({ x = 40, y = 40, tick = 90 })
  check("old rule, pill aboard, capture: cap",
        step(st, inf(W(33), W(40), nil, nil, { carried_pills = 1 }), CP) == GRASS)
  check("old rule, no pill, capture: no cap", step(st, inf(W(33), W(40)), CP) == nil)
  C.LGM_PACE_WITH_PILLS = kp
  C.LGM_PACE_ONLY_CHASING = true
  C.CAPTURE_FULL_SPEED = true
end

-- ── CAPTURE_PICKUP_FIRST ──────────────────────────────────────────────────
print("pickup first")
do
  local st = new_state()
  -- Target (60,40) is 30 squares from the tank at (30,40); man at (33,41).
  local g = S.capture_pickup_goal(st, inf(W(33), W(41)), CP)
  check("far capture, man out: meet", g and g.kind == "rescue_lgm", g and g.kind)
  check("meet drives to the man's square", g and g.mx == 33 and g.my == 41)
  check("meet uses his live position", g and g.wx == W(33) and g.wy == W(41))
  check("meet recorded", st._capture_pickup ~= nil)
  check("meet goal is not paced", g and S.lgm_pace_cap(st, inf(W(33), W(41)), g) == nil)
  g = S.capture_pickup_goal(st, inf(W(32), W(41)), CP)
  check("man moves: meet follows him", g and g.mx == 32)
  local g2 = S.capture_pickup_goal(st, inf(W(33), W(41)), CB)
  check("far capture_base, man out: meet", g2 and g2.kind == "rescue_lgm")

  -- Man back in: capture goes on, record cleared.
  local i = inf(W(30), W(40)); i.man_status = C.LGM_INTANK
  check("man in: no meet", S.capture_pickup_goal(st, i, CP) == nil)
  check("man in: record cleared", st._capture_pickup == nil)

  -- Near: exactly 10 squares is near (not more than 10).
  st = new_state()
  local near = { kind = "capture_pill", mx = 40, my = 40 }
  check("target 10 away: go now", S.capture_pickup_goal(st, inf(W(33), W(41)), near) == nil)
  local edge = { kind = "capture_pill", mx = 41, my = 40 }
  check("target 11 away: meet", S.capture_pickup_goal(st, inf(W(33), W(41)), edge) ~= nil)
  -- Euclidean: (37,47) is 7 east, 7 south = 9.9 squares; Manhattan 14.
  st = new_state()
  local diag = { kind = "capture_pill", mx = 37, my = 47 }
  check("diagonal 9.9 away: go now", S.capture_pickup_goal(st, inf(W(33), W(41)), diag) == nil)

  -- Dead man: not out.
  i = inf(W(33), W(41)); i.man_status = C.LGM_DEAD
  check("man dead: no meet", S.capture_pickup_goal(new_state(), i, CP) == nil)
  -- Other goal kinds: no meet.
  check("attack_pill: no meet", S.capture_pickup_goal(new_state(), inf(W(33), W(41)), AP) == nil)

  -- Exempt captures.
  for _, f in ipairs({ "sea", "reposition", "_for_take", "kill_grab" }) do
    local gx = { kind = "capture_pill", mx = 60, my = 40 }
    gx[f] = true
    check(f .. ": no meet", S.capture_pickup_goal(new_state(), inf(W(33), W(41)), gx) == nil)
  end
  st = new_state(); st._pt2_lock = {}
  check("finish capture lock: no meet", S.capture_pickup_goal(st, inf(W(33), W(41)), CP) == nil)
  st = new_state(); st.lgm_stranded = true
  check("stranded man: no meet (rescue_lgm owns it)",
        S.capture_pickup_goal(st, inf(W(33), W(41)), CP) == nil)
  st = new_state(); st.lgm_walled = "ring"
  check("walled man: no meet", S.capture_pickup_goal(st, inf(W(33), W(41)), CP) == nil)

  -- Capture goal replaced by another goal mid-meet: record cleared.
  st = new_state()
  S.capture_pickup_goal(st, inf(W(33), W(41)), CP)
  check("goal changes: no meet", S.capture_pickup_goal(st, inf(W(33), W(41)), AP) == nil)
  check("goal changes: record cleared", st._capture_pickup == nil)
end

print("pickup first: knob off")
do
  -- M.steer only calls capture_pickup_goal with the knob on; check the
  -- gate in the source so knob off cannot reach it.
  local f = io.open("steering.lua", "r")
  local src = f:read("*a"); f:close()
  check("steer gates the meet on the knob",
        src:find("if C.CAPTURE_PICKUP_FIRST then\n    drive_goal = M.capture_pickup_goal", 1, true) ~= nil)
end

-- ── Builder stays in on a far capture (builder.capture_far) ──────────────
-- No pool job, farm or road sends him out on a far capture drive, or the
-- tank would turn back for him the tick he left (the meet above).
print("builder: no send on a far capture")
do
  _G.cpf_estimate_tank_travel_ticks = _G.cpf_estimate_tank_travel_ticks
                                      or function() return 50 end
  _G.KIND_NORMAL = _G.KIND_NORMAL or 0
  local danger = require("danger")
  local B  = require("builder")
  local BP = require("builder_pool")
  danger.tank_fire_age = function() return nil, nil end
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
  local function far_p()  return { kind = "capture_pill", mx = 111, my = 100 } end
  local function near_p() return { kind = "capture_pill", mx = 110, my = 100 } end
  local function far_b()  return { kind = "capture_base", mx = 100, my = 120 } end
  local function near_b() return { kind = "capture_base", mx = 104, my = 100 } end

  local m, ok, why = run(far_p())
  check("far capture_pill (11): suppressed", m == "suppressed", m)
  check("far capture_pill: pool says no", ok == false, why)
  m, ok, why = run(near_p())
  check("near capture_pill (10): opportunistic (as today)", m == "opportunistic", m)
  check("near capture_pill: pool eligible", ok == true, why)
  m, ok = run(far_b())
  check("far capture_base: suppressed", m == "suppressed", m)
  check("far capture_base: pool says no", ok == false)
  m = run(near_b())
  check("near capture_base: opportunistic (as today)", m == "opportunistic", m)
  local sea = far_p(); sea.substate = "seek_trees"
  sea.sea = { trees_need = 21, S = { 103, 100 }, F = { 102, 100 } }
  m = run(sea)
  check("far sea capture: gather (unchanged)", m == "gather", m)
  local ft = far_p(); ft._for_take = 7
  check("far take fetch: capture_far false", B.capture_far({}, bi(100, 100), ft) == false)
  check("far lock: capture_far false",
        B.capture_far({ _pt2_lock = {} }, bi(100, 100), far_p()) == false)
  -- Harvest resume is held on a far capture, kept on a near one.
  local i = bi(100, 100); i.carried_pills = 1
  local st = { tick = 10577, builder = {}, goal = far_p(),
               _place_resume = { mx = 101, my = 101 } }
  B.set_mode(st, { pills = {}, bases = {}, pill_at = {} }, i, st.goal)
  check("far capture: harvest resume held", st.builder.place_resume == nil
        and st.builder.mode == "suppressed", st.builder.mode)
  st.builder, st.goal = {}, near_p()
  B.set_mode(st, { pills = {}, bases = {}, pill_at = {} }, i, st.goal)
  check("near capture: harvest resume goes", st.builder.place_resume == true,
        st.builder.mode)

  -- Knob off: the old modes.
  C.CAPTURE_PICKUP_FIRST = false
  m = run(far_p())
  check("knob off: far capture_pill opportunistic (old)", m == "opportunistic", m)
  m = run(far_b())
  check("knob off: far capture_base opportunistic (old)", m == "opportunistic", m)
  check("knob off: capture_far false", B.capture_far({}, bi(100, 100), far_p()) == false)
  C.CAPTURE_PICKUP_FIRST = true
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
