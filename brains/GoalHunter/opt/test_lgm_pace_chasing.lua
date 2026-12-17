-- =========================================================================
-- test_lgm_pace_chasing.lua — standalone unit tests (2026-12-08) for
-- C.LGM_PACE_ONLY_CHASING: steering.lgm_pace_cap / steering.lgm_chase_pace.
--
-- Andrew: the tank only slows for its builder when he walks back to it and
-- would not catch up otherwise. No cap while he walks out or works at his
-- square, no cap while he walks back and the gap closes; the cap while he
-- walks back and the gap grows. Knob off: the old pacing decision.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_lgm_pace_chasing.lua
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

local terrain = {}
local function sq(mx, my) return my * 256 + mx end
U.ttype = function(mx, my) return terrain[sq(mx, my)] or C.T_GRASS end

local S = require("steering")
local GRASS = C.MAN_SPEED[C.T_GRASS]

-- ── Knob ──────────────────────────────────────────────────────────────────
print("knob")
check("on by default (HELM)", C.LGM_PACE_ONLY_CHASING == true, C.LGM_PACE_ONLY_CHASING)
check("keel off", C.PRESETS.keel.LGM_PACE_ONLY_CHASING == false,
      C.PRESETS.keel.LGM_PACE_ONLY_CHASING)
check("mast off", C.PRESETS.mast.LGM_PACE_ONLY_CHASING == false,
      C.PRESETS.mast.LGM_PACE_ONLY_CHASING)
local in_names = false
for _, n in ipairs(require("pool_render").C_NAMES or {}) do
  if n == "LGM_PACE_ONLY_CHASING" then in_names = true end
end
check("in pool_render C_NAMES", in_names)

-- ── Fixture ───────────────────────────────────────────────────────────────
-- Tank at (30,40); job square (40,40), 10 squares east.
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
local GOAL = { kind = "attack_pill" }
local function step(state, info, goal)
  state.tick = state.tick + 1
  return S.lgm_pace_cap(state, info, goal or GOAL)
end
local function phase(state, info)
  local _, ph = S.lgm_chase_pace(state, info)
  return ph
end

-- Walk him out (31 -> 40), work (on 40), then back toward the tank. Returns
-- the state after he has left the box on his way back.
local function out_and_back(state, tank_wx)
  for mx = 31, 40 do step(state, inf(W(mx), W(40), tank_wx)) end
  for _ = 1, 5 do step(state, inf(W(40), W(40), tank_wx)) end
  step(state, inf(W(40) - 64, W(40), tank_wx))
  return state
end

-- ── Knob on ───────────────────────────────────────────────────────────────
print("knob on: going out / working")
do
  local st = new_state({ x = 40, y = 40, tick = 90 })
  local capped = 0
  for mx = 31, 39 do
    if step(st, inf(W(mx), W(40))) ~= nil then capped = capped + 1 end
  end
  check("going out: no cap", capped == 0, capped)
  check("going out: phase out", phase(st, inf(W(39), W(40))) == "out", phase(st, inf(W(39), W(40))))
  for _ = 1, 5 do
    if step(st, inf(W(40), W(40))) ~= nil then capped = capped + 1 end
  end
  check("working at the square: no cap", capped == 0, capped)
  check("working: phase work", phase(st, inf(W(40), W(40))) == "work", phase(st, inf(W(40), W(40))))
  -- The tank drives away from him while he walks out: still no cap.
  st = new_state({ x = 40, y = 40, tick = 90 })
  for i = 0, 8 do
    if step(st, inf(W(31 + i), W(40), W(30) - i * 512)) ~= nil then capped = capped + 1 end
  end
  check("going out, tank driving away: no cap", capped == 0, capped)
end

print("knob on: walking back")
do
  -- Tank parked: the gap closes every tick.
  local st = out_and_back(new_state({ x = 40, y = 40, tick = 90 }))
  local capped = 0
  for i = 1, 20 do
    if step(st, inf(W(40) - 64 - i * 40, W(40))) ~= nil then capped = capped + 1 end
  end
  check("back, tank parked (closing): no cap", capped == 0, capped)

  -- Tank drives toward him: closing.
  st = out_and_back(new_state({ x = 40, y = 40, tick = 90 }))
  capped = 0
  for i = 1, 10 do
    if step(st, inf(W(40) - 64 - i * 20, W(40), W(30) + i * 60)) ~= nil then capped = capped + 1 end
  end
  check("back, tank drives toward him: no cap", capped == 0, capped)

  -- Tank drives away (west) faster than he walks: cap from the 2nd tick.
  st = out_and_back(new_state({ x = 40, y = 40, tick = 90 }))
  local caps = {}
  for i = 1, 5 do
    caps[i] = step(st, inf(W(40) - 64 - i * 16, W(40), W(30) - i * 48))
  end
  check("back, gap growing: cap = his grass speed", caps[2] == GRASS and caps[5] == GRASS,
        tostring(caps[2]) .. "," .. tostring(caps[5]))
  check("back, gap growing: phase chase",
        phase(st, inf(W(40) - 64 - 6 * 16, W(40), W(30) - 6 * 48)) == "chase")
  -- Paced: the tank now crawls and he wins the gap back below its smallest.
  local mx_wu = W(40) - 64 - 6 * 16
  local tx = W(30) - 6 * 48
  local released = false
  for _ = 1, 40 do
    mx_wu = mx_wu - 16; tx = tx - 4
    if step(st, inf(mx_wu, W(40), tx)) == nil then released = true; break end
  end
  check("back, gap won back below its smallest: cap off", released)
end

print("knob on: chase cap hysteresis (round 4 finding 14)")
do
  check("LGM_PACE_CHASE_MARGIN_WU = 128", C.LGM_PACE_CHASE_MARGIN_WU == 128, C.LGM_PACE_CHASE_MARGIN_WU)
  local st = out_and_back(new_state({ x = 40, y = 40, tick = 90 }))
  local my = W(40)
  local mx = W(40) - 64 - 16
  local tx = W(30) - 48
  step(st, inf(mx, my, tx))                        -- smallest gap set
  local dmin = st._lgm_chase.dmin
  tx = tx - 48
  check("gap grows: chase", step(st, inf(mx, my, tx)) == GRASS)
  -- Gap 10 wu below the smallest: old rule released, now still capped.
  check("10 wu below smallest: still capped", step(st, inf(tx + dmin - 10, my, tx)) == GRASS)
  check("127 wu below smallest: still capped", step(st, inf(tx + dmin - 127, my, tx)) == GRASS)
  check("129 wu below smallest: cap off", step(st, inf(tx + dmin - 129, my, tx)) == nil)
  check("chasing latch cleared", st._lgm_chase.chasing == nil)
  local saved = C.LGM_PACE_CHASE_MARGIN_WU
  C.LGM_PACE_CHASE_MARGIN_WU = 0
  st = out_and_back(new_state({ x = 40, y = 40, tick = 90 }))
  mx = W(40) - 64 - 16; tx = W(30) - 48
  step(st, inf(mx, my, tx)); dmin = st._lgm_chase.dmin
  tx = tx - 48
  step(st, inf(mx, my, tx))
  check("margin 0: 1 wu below smallest = cap off (old)", step(st, inf(tx + dmin - 1, my, tx)) == nil)
  -- Round 5 finding 5: margin 0 at exactly the smallest gap = cap off
  -- ("closing"), as the old rule.
  st = out_and_back(new_state({ x = 40, y = 40, tick = 90 }))
  mx = W(40) - 64 - 16; tx = W(30) - 48
  step(st, inf(mx, my, tx)); dmin = st._lgm_chase.dmin
  tx = tx - 48
  step(st, inf(mx, my, tx))
  check("margin 0: gap = smallest -> closing, cap off (old)",
        phase(st, inf(tx + dmin, my, tx)) == "closing" and st._lgm_chase.chasing == nil)
  -- Review round 6 finding 6: margin 0 = the rule before round 4
  -- (a0448ec8e^), tick for tick. That rule had no latch: d < dmin -> dmin = d,
  -- no cap; d > dmin -> cap; d == dmin -> no cap. 2,000 random gap walks with
  -- many equal gaps (integer steps of 0 or +-16 wu).
  local function old_rule(o, d)
    if not o.dmin or d < o.dmin then o.dmin = d; return "closing" end
    if d > o.dmin then return "chase" end
    return "closing"
  end
  local seed, diff, ties = 12345, 0, 0
  local function rnd(n) seed = (seed * 1103515245 + 12345) % 2147483648; return seed % n end
  for run = 1, 2000 do
    st = out_and_back(new_state({ x = 40, y = 40, tick = 90 }))
    st._lgm_chase.dmin, st._lgm_chase.chasing = nil, nil
    local o = {}
    tx = W(30) - 48
    local gap = 200 + rnd(400)
    for _ = 1, 30 do
      local r = rnd(5)
      if r == 1 then gap = gap + 16 elseif r == 2 then gap = math.max(0, gap - 16) end
      if o.dmin and gap == o.dmin then ties = ties + 1 end
      local want = old_rule(o, gap)
      local got = phase(st, inf(tx + gap, my, tx))
      if got ~= want then diff = diff + 1 end
    end
  end
  check("margin 0 = rule before round 4, 2,000 walks x 30 ticks", diff == 0, diff)
  check("the walks had equal gaps", ties > 1000, ties)
  C.LGM_PACE_CHASE_MARGIN_WU = saved

  -- Round 5 finding 5: smallest gap below the margin (0.4 tile = 102 wu).
  -- dmin - margin < 0, so the old exit could never pass; now the cap ends
  -- when he is within the margin of the tank.
  st = out_and_back(new_state({ x = 40, y = 40, tick = 90 }))
  tx = W(30) - 48
  step(st, inf(tx + 102, my, tx))                   -- smallest gap 102 wu
  check("small dmin: smallest gap 102", math.abs(st._lgm_chase.dmin - 102) < 1e-9, st._lgm_chase.dmin)
  check("small dmin: gap 300 -> chase", step(st, inf(tx + 300, my, tx)) == GRASS)
  check("small dmin: gap 129 -> still capped", step(st, inf(tx + 129, my, tx)) == GRASS)
  check("small dmin: gap 128 (= margin) -> cap off", step(st, inf(tx + 128, my, tx)) == nil)
  check("small dmin: chasing latch cleared", st._lgm_chase.chasing == nil)
end

print("knob on: other cases")
do
  -- He turned back before reaching the square, tank driving away.
  local st = new_state({ x = 40, y = 40, tick = 90 })
  for mx = 31, 35 do step(st, inf(W(mx), W(40))) end
  local c1 = step(st, inf(W(35) - 64, W(40), W(30) - 48))
  local c2 = step(st, inf(W(35) - 80, W(40), W(30) - 200))
  check("turned back early, gap growing: cap", c1 == nil and c2 == GRASS,
        tostring(c1) .. "," .. tostring(c2))

  -- No job on record: he can only be walking back.
  st = new_state(nil)
  c1 = step(st, inf(W(35), W(40)))
  c2 = step(st, inf(W(35) - 16, W(40), W(30) - 100))
  check("no dispatch record, gap growing: cap", c1 == nil and c2 == GRASS,
        tostring(c1) .. "," .. tostring(c2))

  -- Farming and capture: the rule applies to them too (capture only with
  -- C.CAPTURE_FULL_SPEED off; test_capture_pickup.lua covers it on).
  local kcf = C.CAPTURE_FULL_SPEED
  C.CAPTURE_FULL_SPEED = false
  for _, g in ipairs({ "capture_pill", "capture_base" }) do
    st = out_and_back(new_state({ x = 40, y = 40, tick = 90 }))
    step(st, inf(W(39), W(40), W(30) - 48), { kind = g })
    local c = step(st, inf(W(39) - 16, W(40), W(30) - 200), { kind = g })
    check(g .. ": chase is paced", c == GRASS, c)
  end
  C.CAPTURE_FULL_SPEED = kcf
  st = out_and_back(new_state({ x = 40, y = 40, tick = 90 }))
  st.builder.last_action = BUILDMODE_FARM
  step(st, inf(W(39), W(40), W(30) - 48))
  check("farming: chase is paced", step(st, inf(W(39) - 16, W(40), W(30) - 200)) == GRASS)

  -- Exempt goals and the walled-in builder: no cap even while chasing.
  for _, g in ipairs({ "escape_water", "rescue_lgm" }) do
    st = out_and_back(new_state({ x = 40, y = 40, tick = 90 }))
    step(st, inf(W(39), W(40), W(30) - 48), { kind = g })
    local c = step(st, inf(W(39) - 16, W(40), W(30) - 200), { kind = g })
    check(g .. ": no cap", c == nil, c)
  end
  local kw = C.LGM_WALLED_KILL
  C.LGM_WALLED_KILL = true
  st = out_and_back(new_state({ x = 40, y = 40, tick = 90 }))
  st.lgm_walled = "on_wall"
  step(st, inf(W(39), W(40), W(30) - 48))
  check("walled in: no cap", step(st, inf(W(39) - 16, W(40), W(30) - 200)) == nil)
  C.LGM_WALLED_KILL = kw

  -- Bridge: a road job on a river square on the tank's next step keeps the
  -- cap while he walks out. Off the path: no cap.
  terrain[sq(31, 40)] = C.T_RIVER
  st = new_state({ x = 31, y = 40, tick = 90 })
  st.pf.next_mx, st.pf.next_my = 31, 40
  check("bridge on the next step, going out: cap", step(st, inf(W(30) + 40, W(40))) == GRASS)
  check("bridge: phase bridge", phase(st, inf(W(30) + 60, W(40))) == "bridge")
  st.pf.next_mx, st.pf.next_my = 30, 41
  check("river job off the path, going out: no cap", step(st, inf(W(30) + 80, W(40))) == nil)
  terrain[sq(31, 40)] = nil

  -- Boat full stop is kept, even while he walks out.
  st = new_state({ x = 40, y = 40, tick = 90 })
  st.builder.lgm_nearby = true
  check("boat, builder nearby: full stop (0)",
        step(st, inf(W(31), W(40), nil, nil, { inboat = true })) == 0)
  -- Arriving soon: no cap even in a chase.
  st = out_and_back(new_state({ x = 40, y = 40, tick = 90 }))
  step(st, inf(W(39), W(40), W(30) - 48))
  st.builder.lgm_nearby = true
  st.builder.lgm_arrival_ticks = C.LGM_NEARBY_NOPACE_TICKS - 1
  check("arriving soon: no cap", step(st, inf(W(39) - 16, W(40), W(30) - 200)) == nil)

  -- Back in the tank: the record is cleared.
  st = out_and_back(new_state({ x = 40, y = 40, tick = 90 }))
  local i = inf(W(30), W(40)); i.man_status = C.LGM_INTANK
  step(st, i)
  check("in the tank: chase record cleared", st._lgm_chase == nil, st._lgm_chase)
end

-- ── Knob off: the old decision ────────────────────────────────────────────
print("knob off: the old pacing")
do
  C.LGM_PACE_ONLY_CHASING = false
  local kcf = C.CAPTURE_FULL_SPEED
  C.CAPTURE_FULL_SPEED = false   -- the old decision in full
  local st = new_state({ x = 40, y = 40, tick = 90 })
  check("going out on a build: cap", step(st, inf(W(33), W(40))) == GRASS)
  check("working on the square: cap",
        step(st, inf(W(40), W(40))) == GRASS)
  st.builder.last_action = BUILDMODE_FARM
  check("farming: no cap", step(st, inf(W(33), W(40))) == nil)
  st.builder.last_action = nil
  check("capture_pill: no cap", step(st, inf(W(33), W(40)), { kind = "capture_pill" }) == nil)
  local kp = C.LGM_PACE_WITH_PILLS
  C.LGM_PACE_WITH_PILLS = true
  check("capture_pill with a pill aboard: cap",
        step(st, inf(W(33), W(40), nil, nil, { carried_pills = 1 }), { kind = "capture_pill" }) == GRASS)
  C.LGM_PACE_WITH_PILLS = kp
  check("escape_water: no cap", step(st, inf(W(33), W(40)), { kind = "escape_water" }) == nil)
  st.builder.lgm_nearby = true
  check("boat, builder nearby: full stop (0)",
        step(st, inf(W(33), W(40), nil, nil, { inboat = true })) == 0)
  st.builder.lgm_arrival_ticks = C.LGM_NEARBY_NOPACE_TICKS - 1
  check("arriving soon: no cap", step(st, inf(W(33), W(40))) == nil)
  check("knob off: no chase record", st._lgm_chase == nil, st._lgm_chase)
  C.CAPTURE_FULL_SPEED = kcf
  C.LGM_PACE_ONLY_CHASING = true
end

-- ── C.LGM_NEARBY_NEEDS_OUT: a stale lgm_nearby with him in the tank ──────
-- g41 p2 (hvm4): back in the tank, flag still set, boat stopped 320 s.
print("LGM_NEARBY_NEEDS_OUT")
do
  check("LGM_NEARBY_NEEDS_OUT on (HELM)", C.LGM_NEARBY_NEEDS_OUT == true)
  check("PRESETS.mast off", C.PRESETS.mast.LGM_NEARBY_NEEDS_OUT == false)
  check("PRESETS.keel off", C.PRESETS.keel.LGM_NEARBY_NEEDS_OUT == false)
  local cap_goal = { kind = "capture_pill" }
  local st = new_state(nil)
  st.builder.lgm_nearby = true
  local i = inf(W(30), W(40), nil, nil, { inboat = true }); i.man_status = C.LGM_INTANK
  check("in the tank, stale nearby flag, boat: no stop", step(st, i, cap_goal) == nil)
  check("out and nearby, boat: still the full stop (0)",
        step(st, inf(W(31), W(40), nil, nil, { inboat = true }), cap_goal) == 0)
  C.LGM_NEARBY_NEEDS_OUT = false
  i = inf(W(30), W(40), nil, nil, { inboat = true }); i.man_status = C.LGM_INTANK
  check("knob off: stale flag stops the boat (old)", step(st, i, cap_goal) == 0)
  C.LGM_NEARBY_NEEDS_OUT = true
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
