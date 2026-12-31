-- =========================================================================
-- test_fast_setup.lua -- standalone unit tests (2026-11-18) for
-- fast_setup.lua (C.PT2_FAST_SETUP, Andrew's spec, Nov 18):
--   * the knob is on by default and off in PRESETS.keel and PRESETS.mast
--   * dir16 and the unit vector match the engine's 16 directions
--   * setup_t: the setup point leaves the range of every pill that reaches
--     the run line, chained pills too; a pill off the line does not count
--   * shot_ok: a miss, a pill (our blocker) and cover on the line all fail
--   * final_angle: the middle of the clear run, from the aim corner side
--   * plan: back-projection onto the dir16 line, the facing from S rounds
--     to D, the qualify test at F and the leeway ring, and each fallback
--   * live fire test: the points 1..4 engine ticks ahead must pass too
-- The shell sim here is a straight line on the square grid, not the
-- engine's; the tests check the logic, not the engine geometry.
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_fast_setup.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

if math.atan2 then
  local _atan1, _atan2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _atan1(y) else return _atan2(y, x) end end
end

local C  = require("constants")
local U  = require("util")
local FS = require("fast_setup")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end
local function near(a, b, tol) return math.abs(a - b) <= (tol or 1e-6) end

-- ── Knob ──────────────────────────────────────────────────────────────────
print("knob")
check("on by default", C.PT2_FAST_SETUP == true, C.PT2_FAST_SETUP)
check("keel off", C.PRESETS.keel.PT2_FAST_SETUP == false, C.PRESETS.keel.PT2_FAST_SETUP)
check("mast off", C.PRESETS.mast.PT2_FAST_SETUP == false, C.PRESETS.mast.PT2_FAST_SETUP)
-- PT2_FAST_SETUP_BLOCKED_REPLAN (2026-12-10, g066 bot1): on in HELM, off
-- in KEEL and MAST
check("blocked replan on by default", C.PT2_FAST_SETUP_BLOCKED_REPLAN == true)
check("blocked replan keel off", C.PRESETS.keel.PT2_FAST_SETUP_BLOCKED_REPLAN == false)
check("blocked replan mast off", C.PRESETS.mast.PT2_FAST_SETUP_BLOCKED_REPLAN == false)
do
  local in_names = false
  for _, n in ipairs(require("pool_render").C_NAMES or {}) do
    if n == "PT2_FAST_SETUP_BLOCKED_REPLAN" then in_names = true end
  end
  check("blocked replan in pool_render C_NAMES", in_names)
end
-- PT2_FAST_SETUP_BODY_FIT (2026-12-10): on in HELM, off in KEEL and MAST
check("body fit on by default", C.PT2_FAST_SETUP_BODY_FIT == true)
check("body fit keel off", C.PRESETS.keel.PT2_FAST_SETUP_BODY_FIT == false)
check("body fit mast off", C.PRESETS.mast.PT2_FAST_SETUP_BODY_FIT == false)
do
  local in_names = false
  for _, n in ipairs(require("pool_render").C_NAMES or {}) do
    if n == "PT2_FAST_SETUP_BODY_FIT" then in_names = true end
  end
  check("body fit in pool_render C_NAMES", in_names)
end

-- ── dir16 / unit ──────────────────────────────────────────────────────────
print("dir16")
check("8 -> 0", FS.dir16(8) == 0)
check("8.01 -> 16", FS.dir16(8.01) == 16)
check("173 -> 176", FS.dir16(173) == 176)
check("249 -> 0", FS.dir16(249) == 0)
local ux, uy = FS.unit(64)
check("64 is east", near(ux, 1) and near(uy, 0, 1e-9))
ux, uy = FS.unit(0)
check("0 is north", near(ux, 0, 1e-9) and near(uy, -1))

-- ── setup_t ───────────────────────────────────────────────────────────────
print("setup_t")
do
  -- F at the origin, run line toward the east (u = north... use u = east,
  -- so S = F - t*u lies to the west).
  local fx, fy, ux1, uy1 = 0, 0, 1, 0
  local R = 1000
  -- a pill 600 wu east of F: |F - t u - P| = R at t = 400 (west exit)
  local t = FS.setup_t(fx, fy, ux1, uy1, { { 600, 0 } }, R)
  check("one pill: exit at 400", near(t, 400, 1e-6), t)
  -- a second pill whose range starts on the run line at t = 300 and
  -- ends at t = 1300: it reaches the line, so S moves to 1300
  t = FS.setup_t(fx, fy, ux1, uy1, { { 600, 0 }, { -800, 0 } }, R)
  check("chained pill: exit at 1800", near(t, 1800, 1e-6), t)
  -- a pill whose range meets the line only beyond the run does not count
  t = FS.setup_t(fx, fy, ux1, uy1, { { 600, 0 }, { -2000, 0 } }, R)
  check("pill past the run: no effect", near(t, 400, 1e-6), t)
  -- a pill that never reaches the line
  t = FS.setup_t(fx, fy, ux1, uy1, { { 0, 5000 } }, R)
  check("no pill on the line: 0", t == 0, t)
end

-- ── A grid shot sim ──────────────────────────────────────────────────────
-- Squares the ray from (x, y) at angle ang crosses, sampled every 8 wu for
-- len wu. blockers: { [sq] = "pill" | "wall" }.
local function sq(mx, my) return my * 256 + mx end
local function make_env(pmx, pmy, blockers, len)
  local function walk(x, y, ang)
    local dx, dy = FS.unit(ang)
    local out, last = {}, -1
    for s = 0, len, 8 do
      local mx, my = math.floor((x + dx * s) / 256), math.floor((y + dy * s) / 256)
      local k = sq(mx, my)
      if k ~= last then last = k; out[#out + 1] = { mx = mx, my = my } end
    end
    return out
  end
  return {
    pmx = pmx, pmy = pmy,
    sim = walk,
    obs = function(x, y, ang)
      local shots = 0
      for _, t in ipairs(walk(x, y, ang)) do
        if t.mx == pmx and t.my == pmy then return shots, nil, true end
        local b = blockers[sq(t.mx, t.my)]
        if b == "pill" then return math.huge, "pill" end
        if b == "wall" then shots = shots + 5 end
      end
      return shots, nil, false
    end,
  }
end

-- ── shot_ok ───────────────────────────────────────────────────────────────
print("shot_ok")
do
  -- pill at square (10,10); tank at (15,10) square centre, west = 192
  local env = make_env(10, 10, {}, 2048)
  local x, y = 15 * 256 + 128, 10 * 256 + 128
  check("clear shot", FS.shot_ok(env, x, y, 192) == true)
  local ok, why = FS.shot_ok(env, x, y, 0)
  check("miss", not ok and why == "miss", why)
  env = make_env(10, 10, { [sq(12, 10)] = "pill" }, 2048)
  ok, why = FS.shot_ok(env, x, y, 192)
  check("our blocker pill on the line fails", not ok and why == "pill", why)
  env = make_env(10, 10, { [sq(12, 10)] = "wall" }, 2048)
  ok, why = FS.shot_ok(env, x, y, 192)
  check("a wall on the line fails", not ok and why == "cover", why)
  env = make_env(10, 10, {}, 3 * 256)
  ok, why = FS.shot_ok(env, x, y, 192)
  check("out of range fails", not ok and why == "miss", why)
end

-- ── final_angle ───────────────────────────────────────────────────────────
print("final_angle")
do
  -- pill (10,10), tank at (15,10) centre. A blocker pill at (12,11) under
  -- the line. From the corner bearing a0 (south of the line, aimed at the
  -- blocker side) the sweep walks toward the centre bearing 192.
  local env = make_env(10, 10, { [sq(12, 11)] = "pill" }, 2048)
  local x, y = 15 * 256 + 128, 10 * 256 + 128
  local a0 = 192 - 6                  -- 6 brads south of west
  local ang, lo, hi = FS.final_angle(env, x, y, a0, 192)
  check("a lane is found", ang ~= nil, ang)
  check("lane starts clear", ang and FS.shot_ok(env, x, y, lo))
  check("lane ends clear", ang and FS.shot_ok(env, x, y, hi))
  check("angle is the middle", ang and near(ang, (lo + hi) / 2, 1e-9), ang)
  check("the step before the lane fails", ang and not FS.shot_ok(env, x, y, lo - FS.TAP))
  check("the step after the lane fails", ang and not FS.shot_ok(env, x, y, hi + FS.TAP))
  -- everything blocked: no angle
  env = make_env(10, 10, { [sq(14, 10)] = "pill", [sq(14, 11)] = "pill", [sq(14, 9)] = "pill" }, 2048)
  check("no lane: nil", FS.final_angle(env, x, y, a0, 192) == nil)
end

-- ── plan ──────────────────────────────────────────────────────────────────
print("plan")
local function base_inp(over)
  local inp = {
    fx = 16 * 256 + 128, fy = 12 * 256 + 64,
    pcx = 10 * 256 + 128, pcy = 10 * 256 + 128,
    pills = { { 10 * 256 + 128, 10 * 256 + 128 } },
    R = 2048 + 128, edge = 0.5, min_t = 2.25 * 256,
    ring_wu = 32, lee_min = 6,
    standable = function() return true end,
    drive_ok = function() return true end,
  }
  inp.a0 = U.aim_at_f(inp.fx, inp.fy, inp.pcx, inp.pcy) % 256
  for k, v in pairs(over or {}) do inp[k] = v end
  return inp
end
do
  local env = make_env(10, 10, {}, 2048)
  local inp = base_inp()
  local p, why, rec = FS.plan(env, inp)
  check("qualifies on an open field", p ~= nil, why)
  if p then
    check("D is dir16 of the angle", p.D == FS.dir16(p.ang), p.D)
    -- S lies on the line F - t*u(D)
    local ux2, uy2 = FS.unit(p.D)
    check("S on the dir16 line", near(p.sx, p.fx - p.t * ux2, 1e-6) and near(p.sy, p.fy - p.t * uy2, 1e-6))
    -- S is outside the pill's range (plus margin)
    local d = math.sqrt((p.sx - inp.pcx) ^ 2 + (p.sy - inp.pcy) ^ 2)
    check("S just outside the range", d >= inp.R - 1e-6 and d <= inp.R + 1, d)
    -- the facing from S toward AP rounds to D, and so from every point
    -- on the run
    local all = true
    for f = 0, 1, 0.125 do
      local px, py = p.sx + (p.fx - p.sx) * f, p.sy + (p.fy - p.sy) * f
      if FS.dir16(U.aim_at_f(px, py, p.apx, p.apy) % 256) ~= p.D then all = false end
    end
    check("facing AP rounds to D along the run", all)
    check("leeway counted", p.lee == 8, p.lee)
    check("phase starts at align", p.phase == "align")
    -- AP is on the ray from F at the final angle
    check("AP on the final ray", near(U.aim_at_f(p.fx, p.fy, p.apx, p.apy) % 256, p.ang, 1e-6))
  end
  -- the shot from F is blocked by our pill: the old path
  env = make_env(10, 10, { [sq(13, 11)] = "pill", [sq(13, 10)] = "pill", [sq(14, 11)] = "pill" }, 2048)
  p, why = FS.plan(env, base_inp())
  check("no lane: old path", p == nil and why == "no_lane", why)
  -- leeway: need more than the ring can give
  env = make_env(10, 10, {}, 2048)
  p, why, rec = FS.plan(env, base_inp({ lee_min = 9 }))
  check("too little leeway: old path", p == nil and why == "leeway", why)
  check("leeway logged", rec.lee == 8, rec.lee)
  -- the setup square is not standable
  p, why = FS.plan(env, base_inp({ standable = function() return false end }))
  check("setup square: old path", p == nil and why == "setup_square", why)
  p, why = FS.plan(env, base_inp({ drive_ok = function() return false end }))
  check("drive line blocked: old path", p == nil and why == "drive_blocked", why)
  -- no hostile pill on the line: the approach offset
  p = FS.plan(env, base_inp({ pills = {} }))
  check("no pill: min_t", p and near(p.t, 2.25 * 256), p and p.t)
  -- a final angle near a sector edge falls back: walk F round the pill in
  -- quarter brads until the plan's angle lands inside the edge margin
  local found, edge_ok = false, true
  for q = 0, 16 * 4 * 4 do
    local a = 176 + q * 0.25
    local inp = base_inp()
    local ux3, uy3 = FS.unit(a)
    inp.fx, inp.fy = inp.pcx - ux3 * 1500, inp.pcy - uy3 * 1500
    inp.a0 = a
    local pp, w, r = FS.plan(env, inp)
    if r.ang and r.D then
      local near_edge = 8 - math.abs(U.adiff(r.D, r.ang)) < inp.edge
      if near_edge then
        found = true
        if not (pp == nil and w == "near_boundary") then edge_ok = false end
      elseif w == "near_boundary" then
        edge_ok = false
      end
    end
  end
  check("sector edge: some angle lands in the margin", found)
  check("sector edge: old path exactly then", edge_ok)
end

-- ── live fire test (lag points) ───────────────────────────────────────────
-- ── body fit (PT2_FAST_SETUP_BODY_FIT) ───────────────────────────────────
-- The engine's circle-vs-square test (tank.c tankNudgeBuildings), R = 112.
print("body fit")
do
  -- g066 / take_blocked_standoff: our cover pill on square (144,131), the
  -- standoff F = (37134,33621), 14 wu east of the square's east edge 37120
  local solid = function(mx, my) return mx == 144 and my == 131 end
  local ok, bmx, bmy = FS.body_fit(37134, 33621, 112, solid)
  check("F beside a pill square: no fit", ok == false and bmx == 144 and bmy == 131, bmx)
  -- the engine pins the tank at x = 37232 (edge + R): there it fits, one
  -- wu nearer it does not (d2 < R*R)
  check("edge + R fits", FS.body_fit(37232, 33621, 112, solid) == true)
  check("edge + R - 1 does not fit", FS.body_fit(37231, 33621, 112, solid) == false)
  -- a corner: the closest point is the square's corner (37120, 33792)
  local solid2 = function(mx, my) return mx == 144 and my == 132 end
  check("corner 79,79 wu away (d 111.7): no fit", FS.body_fit(37199, 33713, 112, solid2) == false)
  check("corner 80,80 wu away fits", FS.body_fit(37200, 33712, 112, solid2) == true)
  check("open field fits", FS.body_fit(37134, 33621, 112, function() return false end) == true)
  -- the plan: F that does not fit is refused first, with the square
  local env = make_env(10, 10, {}, 2048)
  local p, why, rec = FS.plan(env, base_inp({ body_fit = function() return false, 7, 9 end }))
  check("plan: F no fit refused", p == nil and why == "body_fit", why)
  check("plan: the solid square logged", rec.bf_mx == 7 and rec.bf_my == 9)
  -- F fits, S does not: the old way, "setup_body_fit"
  local inp = base_inp()
  inp.body_fit = function(x, y)
    if x == inp.fx and y == inp.fy then return true end
    return false, 1, 2
  end
  p, why = FS.plan(env, inp)
  check("plan: S no fit refused", p == nil and why == "setup_body_fit", why)
  -- room at F and S: the same plan as with no check
  local p1 = FS.plan(env, base_inp({ body_fit = function() return true end }))
  local p0 = FS.plan(env, base_inp())
  check("plan: room accepted, same plan", p1 and p0 and p1.sx == p0.sx and p1.ang == p0.ang)
  -- knob off: plan_from_world passes no body_fit; the plan is unchanged
  -- (the no-check plan above qualifies with F next to anything)
  check("plan: no check, qualifies", p0 ~= nil)
end

print("live fire")
do
  -- A stub env: the shell always crosses the pill square; the obstacle
  -- check finds our blocker pill when the shot starts west of X0.
  local X0 = 15 * 256
  local env = {
    pmx = 10, pmy = 10,
    sim = function() return { { mx = 10, my = 10 } } end,
    obs = function(x, y, ang)
      if x < X0 then return math.huge, "pill at (12,10)" end
      return 0, nil, true
    end,
  }
  local orig_env = FS.world_env
  FS.world_env = function() return env end
  local goal = { mx = 10, my = 10 }
  -- stopped east of X0, facing west: fire
  local info = { tankx = X0 + 40, tanky = 10 * 256 + 128, tank_angle = 192,
                 direction = 192, speed = 0, gunrange = 14 }
  local ok = FS.live_fire_ok(info, goal, {}, nil)
  check("stopped, clear: fire", ok == true)
  -- moving west at engine speed 16: the point 3 ticks on is past X0
  info.speed = 64
  local ok2, why, k = FS.live_fire_ok(info, goal, {}, nil)
  check("lag point on the blocker line: no fire", ok2 == false and k == 3,
        tostring(ok2) .. " " .. tostring(why) .. " k=" .. tostring(k))
  -- moving east (away from X0): every lag point is clear
  info.tank_angle, info.direction = 64, 64
  check("lag points clear: fire", FS.live_fire_ok(info, goal, {}, nil) == true)
  FS.world_env = orig_env
end

-- ── join the run from here, and the move back onto the line ──────────────
print("join and side correction")
do
  -- run line through F = (0,0) along D = 64 (east): S lies to the west
  local fs = { fx = 0, fy = 0, D = 64, apx = 3000, apy = 0, range = 2048,
               pills = { { 3000, 0 } } }
  fs.ux, fs.uy = FS.unit(64)
  -- y grows south; moving east, south is to the right
  check("side: north of the line is left (+)", FS.side_off(fs, -500, -40) > 0)
  check("side: south of the line is right (-)", FS.side_off(fs, -500, 40) < 0)
  -- on the line: the bearing to AP, sector D
  local h, sec = FS.steer_heading(fs, { tankx = -1000, tanky = 5 })
  check("on the line: steer at AP", sec == 64 and math.abs(U.adiff(h, 64)) < 1, h)
  -- 40 wu north: the next sector toward the line (south of east = 80)
  h, sec = FS.steer_heading(fs, { tankx = -1000, tanky = -40 })
  check("north of the line: sector 80", sec == 80 and FS.dir16(h) == 80, tostring(h) .. " " .. tostring(sec))
  h, sec = FS.steer_heading(fs, { tankx = -1000, tanky = 40 })
  check("south of the line: sector 48", sec == 48 and FS.dir16(h) == 48, tostring(h) .. " " .. tostring(sec))
  -- the heading sits the edge margin inside the sector
  check("heading inside the sector edge", math.abs(math.abs(U.adiff(h, 64)) - (8 + C.BLITZ_SETUP_16DIR_EDGE_BRAD)) < 1e-6, h)
  -- join: outside the range, room to move back onto the line
  local ok = FS.can_join(fs, -1000, -40)
  check("join: out of range, room to fix", ok == true)
  ok = FS.can_join(fs, 1500, 0)
  check("no join: inside a pill's range", ok == false)
  ok = FS.can_join(fs, -100, -60)
  check("no join: side offset too big for the run left", ok == false)
  ok = FS.can_join(fs, 100, 0)
  check("no join: past F", ok == false)
end

-- ── fallback: plan fails after the approach went to S ─────────────────────
-- plan_from_world gives nil for a goal with no _pt2, so plan_for_goal fails.
print("fallback")
do
  local info = { tankx = 1000, tanky = 1000 }
  local g = { mx = 10, my = 10, substate = "in_range_position", _approach_start = 5,
              approach_fx = 20.5, approach_fy = 21.5, approach_mx = 20, approach_my = 21,
              _fs_appr = { fx = 12.25, fy = 13.75, mx = 12, my = 13, sfx = 20.5, sfy = 21.5 } }
  local plan = FS.plan_for_goal({}, g, info, {}, 100, nil)
  check("plan fails", plan == nil)
  check("old approach point back", g.approach_fx == 12.25 and g.approach_fy == 13.75
        and g.approach_mx == 12 and g.approach_my == 13, g.approach_fx)
  check("approach runs again", g.substate == "approach" and g._approach_start == nil, g.substate)
  check("fast setup off for this goal", g._fs_off == true and g._fs_appr == nil)
  check("off: no new plan", FS.plan_for_goal({}, g, info, {}, 101, nil) == nil)
  local ax = g.approach_fx
  FS.approach_for_goal({}, g, info, {}, 102, nil)
  check("off: approach not moved", g.approach_fx == ax)
  -- approach not at S (a replan moved it): no undo
  local g2 = { mx = 10, my = 10, substate = "in_range_position",
               approach_fx = 30.5, approach_fy = 31.5, approach_mx = 30, approach_my = 31,
               _fs_appr = { fx = 12.25, fy = 13.75, mx = 12, my = 13, sfx = 20.5, sfy = 21.5 } }
  FS.plan_for_goal({}, g2, info, {}, 100, nil)
  check("approach not S: no undo", g2.approach_fx == 30.5 and g2.substate == "in_range_position"
        and not g2._fs_off, g2.approach_fx)
  -- approach never moved to S: no undo
  local g3 = { mx = 10, my = 10, substate = "in_range_position", approach_fx = 30.5, approach_fy = 31.5 }
  FS.plan_for_goal({}, g3, info, {}, 100, nil)
  check("no S: no undo", g3.substate == "in_range_position" and not g3._fs_off)
end

-- ── undo: the old approach made again from the standoff now ───────────────
-- C.PT2_FAST_SETUP_UNDO_FRESH. 20261205_131558_1_shakedown_bcb bot1
-- t=13612: pill #5 (138,118), standoff F=(35654,32220), S=(35654,32503),
-- saved old point = the v2 hold point (140.03,133.07), 7 squares south.
print("undo fresh")
do
  check("fresh knob on by default", C.PT2_FAST_SETUP_UNDO_FRESH == true, C.PT2_FAST_SETUP_UNDO_FRESH)
  check("fresh knob keel off", C.PRESETS.keel.PT2_FAST_SETUP_UNDO_FRESH == false)
  check("fresh knob mast off", C.PRESETS.mast.PT2_FAST_SETUP_UNDO_FRESH == false)
  local info = { tankx = 35736, tanky = 32486 }
  local function mk()
    return { mx = 138, my = 118, substate = "in_range_position", _approach_start = 5,
             standoff_fx = 35654 / 256, standoff_fy = 32220 / 256, standoff_mx = 139, standoff_my = 125,
             approach_fx = 35654 / 256, approach_fy = 32503 / 256, approach_mx = 139, approach_my = 126,
             _fs_appr = { fx = 140.03, fy = 133.07, mx = 140, my = 133,
                          sfx = 35654 / 256, sfy = 32503 / 256 } }
  end
  -- The tank already stands on the fire line here: it stays (UNDO_ON_LINE,
  -- 2026-12-19). The rest of this block tests the undo itself, knob off.
  local line = C.PT2_FAST_SETUP_UNDO_ON_LINE
  local gl = mk()
  FS.plan_for_goal({}, gl, info, {}, 13612, nil)
  check("on the fire line: stays, no drive back", line == true and gl.substate == "in_range_position", gl.substate)
  C.PT2_FAST_SETUP_UNDO_ON_LINE = false
  local was = C.PT2_FAST_SETUP_UNDO_FRESH
  -- on: standoff + ATTACK_APPROACH_OFFSET away from the pill centre
  C.PT2_FAST_SETUP_UNDO_FRESH = true
  local g = mk()
  FS.plan_for_goal({}, g, info, {}, 13612, nil)
  local sfx, sfy = 35654 / 256, 32220 / 256
  local dx, dy = sfx - 138.5, sfy - 118.5
  local d = math.sqrt(dx * dx + dy * dy)
  local ex, ey = sfx + dx / d * C.ATTACK_APPROACH_OFFSET, sfy + dy / d * C.ATTACK_APPROACH_OFFSET
  check("on: undo ran", g.substate == "approach" and g._fs_off == true, g.substate)
  check("on: not the stale saved point", not (g.approach_fx == 140.03 and g.approach_fy == 133.07),
        string.format("(%.2f,%.2f)", g.approach_fx, g.approach_fy))
  check("on: standoff + offset", near(g.approach_fx, ex, 1e-9) and near(g.approach_fy, ey, 1e-9),
        string.format("(%.2f,%.2f)", g.approach_fx, g.approach_fy))
  check("on: square matches", g.approach_mx == math.floor(ex) and g.approach_my == math.floor(ey),
        tostring(g.approach_mx) .. "," .. tostring(g.approach_my))
  local td = math.sqrt((g.approach_fx - 35736 / 256) ^ 2 + (g.approach_fy - 32486 / 256) ^ 2)
  check("on: within 2 squares of the tank (was 6+)", td < 2, td)
  -- on, no standoff: the saved point (nothing to make it from)
  local g2 = mk(); g2.standoff_fx, g2.standoff_fy, g2.standoff_mx, g2.standoff_my = nil, nil, nil, nil
  FS.plan_for_goal({}, g2, info, {}, 13612, nil)
  check("on, no standoff: saved point", g2.approach_fx == 140.03 and g2.approach_fy == 133.07, g2.approach_fx)
  -- off: the saved point, as before
  C.PT2_FAST_SETUP_UNDO_FRESH = false
  local g3 = mk()
  FS.plan_for_goal({}, g3, info, {}, 13612, nil)
  check("off: stale saved point (old rule)", g3.approach_fx == 140.03 and g3.approach_fy == 133.07
        and g3.approach_mx == 140 and g3.approach_my == 133, g3.approach_fx)
  check("off: undo ran", g3.substate == "approach" and g3._fs_off == true)
  C.PT2_FAST_SETUP_UNDO_FRESH = was
  C.PT2_FAST_SETUP_UNDO_ON_LINE = line
end

-- ── sight length: the arena double takes (Nov 24) ─────────────────────────
-- dt_demo_nov24 run_c21_*: every plan of a double take on open grass was
-- refused (no_lane, or leeway with lee=3), because C.GUNSIGHT_MAX (13.875)
-- went to the C shell sim as 13 (luaL_optinteger): 6.5 squares, not the
-- 7 the tank fires. A Lua copy of the engine shell walk (brain_pathfinder.c
-- simulate_shot_walk, exact mode, classic rules: speed 32, life 8, start
-- add 5, longest sight 14) runs the real F / a0 / pill squares from the logs.
print("sight length")
do
  check("13.875 -> 0 (the engine's longest)", FS.sight_len(C.GUNSIGHT_MAX) == 0, FS.sight_len(C.GUNSIGHT_MAX))
  check("14 -> 0", FS.sight_len(14) == 0)
  check("nil -> 0", FS.sight_len(nil) == 0)
  check("10 stays 10", FS.sight_len(10) == 10)
  -- world_env hands the whole number to the C sim
  local got
  local orig = cpf_simulate_shot_angle
  cpf_simulate_shot_angle = function(x, y, a, st, sl) got = sl; return {} end
  FS.world_env({}, { mx = 1, my = 1 }, {}, nil, C.GUNSIGHT_MAX).sim(0, 0, 0)
  check("plan env: sight 0 to the sim", got == 0, got)
  FS.world_env({}, { mx = 1, my = 1 }, {}, nil, 9).sim(0, 0, 0)
  check("short gun: sight 9 to the sim", got == 9, got)
  cpf_simulate_shot_angle = orig
end
do
  local floor = math.floor
  local function rnd(v) if v >= 0 then return floor(v + 0.5) end return -floor(-v + 0.5) end
  local function step(ang, speed, scale)        -- util.c utilCalcDistance(HP)
    local a = ang - 64; if a < 0 then a = a + 256 end
    local r = a / 256 * 2 * math.pi
    return rnd(speed * math.cos(r) * scale), rnd(speed * math.sin(r) * scale)
  end
  local function walk(ox, oy, ang, sl)
    if sl == 0 then sl = 14 end
    local xa, ya = step(ang, 32, 1)
    local x, y = ox + 5 * xa, oy + 5 * ya
    local xs, ys = step(ang, 32, 256)
    local xacc, yacc = 0, 0
    local out = { { mx = floor(ox / 256), my = floor(oy / 256) } }
    local function add()
      local mx, my = floor(x / 256), floor(y / 256)
      local l = out[#out]
      if mx ~= l.mx or my ~= l.my then out[#out + 1] = { mx = mx, my = my } end
    end
    add()
    for _ = 1, 1 + floor(8 * sl / 2) - 5 do
      xacc, yacc = xacc + xs, yacc + ys
      local xm, ym = floor(xacc / 256), floor(yacc / 256)
      xacc, yacc = xacc - xm * 256, yacc - ym * 256
      x, y = x + xm, y + ym
      add()
    end
    return out
  end
  -- shot_path_obstacle_count with sight 0: a live pill before the target
  -- is math.huge; the diagonal corner skip counts as reached
  local function arena_env(pmx, pmy, other, sl)
    return {
      pmx = pmx, pmy = pmy,
      sim = function(x, y, a) return walk(x, y, a, sl) end,
      obs = function(x, y, a)
        local omx, omy, px, py = floor(x / 256), floor(y / 256)
        for _, t in ipairs(walk(x, y, a, 0)) do
          if t.mx == pmx and t.my == pmy then return 0, nil, true end
          if px and t.mx ~= px and t.my ~= py
             and ((pmx == px and pmy == t.my) or (pmx == t.mx and pmy == py)) then
            return 0, nil, true
          end
          px, py = t.mx, t.my
          if (t.mx ~= omx or t.my ~= omy) and t.mx == other[1] and t.my == other[2] then
            return math.huge, "pill"
          end
        end
        return 0, nil, false
      end,
    }
  end
  local function arena_inp(pmx, pmy, fx, fy, a0)
    return {
      fx = fx, fy = fy, pcx = pmx * 256 + 128, pcy = pmy * 256 + 128, a0 = a0,
      pills = {}, R = 2048 + 128, edge = 0.5, min_t = 2.25 * 256,
      ring_wu = 32, lee_min = 6,
      standable = function() return true end, drive_ok = function() return true end,
    }
  end
  -- name, target square, the other target pill, F, a0, lee at sight 13
  local cases = {
    { "beside_n t=33/391", 126, 118, { 125, 118 }, 30954, 29093, 91.265, nil },
    { "beside_e t=33/333", 125, 118, { 126, 118 }, 33900, 29828, 183.042, 3 },
    { "beside_w t=33/332", 126, 118, { 125, 118 }, 30612, 29828, 72.958, 3 },
    { "diag_n t=33/277",   126, 118, { 125, 117 }, 31674, 28580, 109.109, nil },
    { "diag_nw t=33/291",  126, 118, { 125, 117 }, 30653, 29565, 82.204, nil },
    { "gap_e t=33/270",    124, 118, { 126, 118 }, 33752, 30105, 189.569, nil },
    { "gap_sw t=33/349",   126, 118, { 124, 118 }, 30572, 30890, 53.636, nil },
  }
  for _, c in ipairs(cases) do
    local name, pmx, pmy, other, fx, fy, a0, lee13 = c[1], c[2], c[3], c[4], c[5], c[6], c[7], c[8]
    -- the bug: sight 13
    local p, why, rec = FS.plan(arena_env(pmx, pmy, other, 13), arena_inp(pmx, pmy, fx, fy, a0))
    if lee13 then
      check(name .. ": sight 13 gave leeway lee=" .. lee13, p == nil and why == "leeway" and rec.lee == lee13,
            tostring(why) .. " lee=" .. tostring(rec.lee))
    else
      check(name .. ": sight 13 gave no_lane, every angle a miss",
            p == nil and why == "no_lane" and rec.lane_why.miss and not rec.lane_why.pill, why)
    end
    -- the fix: the engine's longest sight
    local env = arena_env(pmx, pmy, other, 0)
    p, why, rec = FS.plan(env, arena_inp(pmx, pmy, fx, fy, a0))
    check(name .. ": longest sight qualifies", p ~= nil, tostring(why) .. " lee=" .. tostring(rec.lee))
    if p then
      -- every angle in the lane is clear of the other target pill
      local d = U.adiff(rec.lo, rec.hi)
      local all = true
      for k = 0, math.floor(math.abs(d) / FS.TAP + 1e-6) do
        local a = (rec.lo + (d >= 0 and 1 or -1) * k * FS.TAP) % 256
        if not FS.shot_ok(env, fx, fy, a) then all = false end
      end
      check(name .. ": the whole lane is clear", all)
      check(name .. ": fire at the plan angle from F", FS.shot_ok(env, fx, fy, p.ang))
    end
  end
  -- never our blocker: beside_e's lane stops one tap before pill B
  local env = arena_env(125, 118, { 126, 118 }, 0)
  local _, _, rec = FS.plan(env, arena_inp(125, 118, 33900, 29828, 183.042))
  local ok, why = FS.shot_ok(env, 33900, 29828, rec.hi - FS.TAP)
  check("beside_e: one tap past the lane hits pill B", not ok and why == "pill", why)
  check("tally text", FS.why_tally({ pill = 2, miss = 16 }) == "miss:16,pill:2" and FS.why_tally({}) == "-")
end

-- ── shot tracker knob ─────────────────────────────────────────────────────
print("shot tracker knob")
check("own shells only on by default", C.SHOT_TRACK_OWN_SHELLS_ONLY == true)
check("keel off", C.PRESETS.keel.SHOT_TRACK_OWN_SHELLS_ONLY == false)
check("mast off", C.PRESETS.mast.SHOT_TRACK_OWN_SHELLS_ONLY == false)

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
