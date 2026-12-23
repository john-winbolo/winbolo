-- =========================================================================
-- test_return_predict_live_route.lua -- standalone unit tests (Andrew,
-- 2026-12-08) for C.BUILDER_POOL_RETURN_PREDICT_LIVE_ROUTE
-- (builder_pool.lua: live_chain, route_forecast, fwd_forecast, lgm_trip).
--   0. knob: on by default, off in KEEL and MAST; in C_NAMES.
--   1. live_chain: a chain holding steering's next step is kept; an old A*
--      trace (the 1-tile {109,126} of arena fwd_bias M2A s1) is replaced by
--      the Dijkstra trace to pf.dest; a trace without the next step, an
--      idle/failed pf or no next step = no chain.
--   2. route_forecast / fwd_forecast walk the live route with the knob on;
--      knob off = the old "no_route".
--   3. lgm_trip prices the man's walk back to where the tank will be (the
--      M2A case: tank going east, farm south-west), knob off = back == out.
--   4. C.BUILDER_POOL_RETURN_PREDICT_CHASE: chase_back against a tick-step
--      oracle (caught / route end; paced on road and on a slow walk, not on
--      a near capture) and lgm_trip.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_return_predict_live_route.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function() end })
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.OBJECT_TANK, _G.OBJECT_SHOT = _G.OBJECT_TANK or 0, _G.OBJECT_SHOT or 1
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 1
_G.KIND_NORMAL = 0
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.get_terrain = function() return 7 end   -- grass everywhere

-- The Dijkstra trace stub: TRACE[dest key] or nil; counts its calls.
local TRACE, TRACE_CALLS = {}, 0
_G.cpf_dijkstra_trace_path = function(kind, dx, dy)
  TRACE_CALLS = TRACE_CALLS + 1
  assert(kind == 0, "kind must be KIND_NORMAL")
  return TRACE[dy * 256 + dx]
end
-- The man's walk: 8 ticks per tile, Manhattan.
_G.cpf_lgm_travel_ticks_map = function(sx, sy, dx, dy)
  return 8 * (math.abs(dx - sx) + math.abs(dy - sy))
end

local C  = require("constants")
local BP = require("builder_pool")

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

local function info_at(mx, my)
  return { tankx = mx * 256 + 128, tanky = my * 256 + 128, speed = 0,
           man_status = C.LGM_INTANK, inboat = false, trees = 6 }
end
local function row(x0, x1, y)
  local c = {}
  for x = x0, x1 do c[#c + 1] = x; c[#c + 1] = y end
  return c
end
-- The M2A tick 1371: tank on (119,126), steering's next step (120,126),
-- destination the base (139,126), path_chain the old A* trace {109,126}.
local function m2a_state(tick)
  return { tick = tick, pf = { status = "done", next_mx = 120, next_my = 126,
                               dest_mx = 139, dest_my = 126,
                               path_chain = { 109, 126 } } }
end
TRACE[126 * 256 + 139] = row(119, 139, 126)

local saved = C.BUILDER_POOL_RETURN_PREDICT_LIVE_ROUTE

-- ── 0. knob ─────────────────────────────────────────────────────────────
print("knob")
check("default true (HELM)", C.BUILDER_POOL_RETURN_PREDICT_LIVE_ROUTE == true)
check("keel: false", C.PRESETS.keel.BUILDER_POOL_RETURN_PREDICT_LIVE_ROUTE == false)
check("mast: false", C.PRESETS.mast.BUILDER_POOL_RETURN_PREDICT_LIVE_ROUTE == false)
do
  local names = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do names[n] = true end
  check("C_NAMES has it", names.BUILDER_POOL_RETURN_PREDICT_LIVE_ROUTE == true)
end

-- ── 1. live_chain ───────────────────────────────────────────────────────
print("live_chain")
do
  local st = m2a_state(1)
  local ch, src = BP._live_chain(st, st.pf.path_chain)
  check("old A* trace -> Dijkstra trace", src == "dij" and ch == TRACE[126 * 256 + 139], src)

  local cur = row(118, 125, 126)
  st.pf.path_chain = cur
  TRACE_CALLS = 0
  ch, src = BP._live_chain(st, cur)
  check("chain with the next step is kept", src == "chain" and ch == cur, src)
  check("kept chain: no trace call", TRACE_CALLS == 0, TRACE_CALLS)

  -- A long chain of another search (S3 s5 shape: backwards, one row off).
  local other = row(111, 139, 125)
  ch, src = BP._live_chain(st, other)
  check("other search's chain -> Dijkstra trace", src == "dij", src)

  -- The trace does not hold the next step (route keep held an older one).
  st.pf.next_mx, st.pf.next_my = 119, 127
  ch, src = BP._live_chain(st, { 109, 126 })
  check("trace without the next step -> nil", ch == nil and src == "not_current", src)

  st.pf.next_mx, st.pf.next_my = 120, 126
  st.pf.dest_mx, st.pf.dest_my = 50, 50          -- no trace there
  ch, src = BP._live_chain(st, { 109, 126 })
  check("no trace to dest -> nil", ch == nil and src == "not_current", src)

  -- The Dijkstra being rebuilt (no trace this tick): the last good trace to
  -- the same dest serves while it holds the next step (M2A s1 t=2161).
  local sl = m2a_state(5)
  BP._live_chain(sl, { 109, 126 })                   -- stores the good trace
  local keep = TRACE[126 * 256 + 139]
  TRACE[126 * 256 + 139] = nil
  sl.pf.next_mx = 121
  ch, src = BP._live_chain(sl, { 109, 126 })
  check("no trace this tick -> last good trace", src == "dij_last" and ch == keep, src)
  sl.pf.next_mx, sl.pf.next_my = 121, 127
  ch, src = BP._live_chain(sl, { 109, 126 })
  check("last trace without the next step -> nil", ch == nil and src == "not_current", src)
  TRACE[126 * 256 + 139] = keep

  st.pf.dest_mx = -1
  ch, src = BP._live_chain(st, { 109, 126 })
  check("no dest -> nil", ch == nil and src == "no_dest", src)

  local f = { pf = { status = "failed", next_mx = -1, next_my = -1, path_chain = cur } }
  ch, src = BP._live_chain(f, cur)
  check("failed pf -> nil", ch == nil and src == "pf_failed", src)

  local i = { pf = { status = "idle", next_mx = 120, next_my = 126, path_chain = cur } }
  ch, src = BP._live_chain(i, cur)
  check("idle pf -> nil", ch == nil and src == "pf_idle", src)

  local nn = { pf = { status = "running", next_mx = -1, next_my = -1, path_chain = cur } }
  ch, src = BP._live_chain(nn, cur)
  check("no next step -> nil", ch == nil and src == "no_next", src)
end

-- ── 2. route_forecast / fwd_forecast ────────────────────────────────────
print("route_forecast")
do
  local st = m2a_state(10)
  local fc = BP.route_forecast(st, info_at(119, 126))
  check("on: a forecast", fc ~= nil, st._bp_route and st._bp_route.why)
  check("on: chain src dij", st._bp_route.chain_src == "dij", st._bp_route.chain_src)
  check("on: starts at the tank (119,126)", fc and fc.x[1] == 119 and fc.y[1] == 126)
  check("on: next point (120,126)", fc and fc.x[2] == 120 and fc.y[2] == 126)
  check("on: walks east", fc and fc.n > 5 and fc.x[fc.n] > 125, fc and fc.n)
  check("fwd_forecast agrees (next step = route point 2)",
        BP.fwd_forecast(st, info_at(119, 126)) == fc)

  C.BUILDER_POOL_RETURN_PREDICT_LIVE_ROUTE = false
  local so = m2a_state(11)
  local fo = BP.route_forecast(so, info_at(119, 126))
  check("off: nil, no_route (old behaviour)", fo == nil and so._bp_route.why == "no_route",
        so._bp_route.why)
  C.BUILDER_POOL_RETURN_PREDICT_LIVE_ROUTE = saved

  -- Same tick, same chain table: memo hit, no second trace.
  TRACE_CALLS = 0
  BP.route_forecast(st, info_at(119, 126))
  check("memo: no second trace on the same tick", TRACE_CALLS == 0, TRACE_CALLS)

  -- No live route: nil with the reason.
  local sn = m2a_state(12)
  sn.pf.next_mx, sn.pf.next_my = 119, 127
  check("not current: nil", BP.route_forecast(sn, info_at(119, 126)) == nil)
  check("not current: why no_route_not_current",
        sn._bp_route.why == "no_route_not_current", sn._bp_route.why)
end

-- ── 3. lgm_trip: the M2A farm trip south-west while the tank goes east ──
print("lgm_trip (CHASE off)")
do
  local savedc = C.BUILDER_POOL_RETURN_PREDICT_CHASE
  C.BUILDER_POOL_RETURN_PREDICT_CHASE = false
  -- Farm (118,128): out = 8 x 3 = 24, horizon 24 + 20 = 44 ticks; grass is
  -- 256/12 = 21.3 ticks a tile, so the tank is 2 tiles east, (121,126).
  local st = m2a_state(20)
  local out, trip, det = BP.lgm_trip(st, info_at(119, 126), 118, 128)
  check("on: out 24", out == 24, out)
  check("on: src route", det.src == "route", det.src)
  check("on: predicted (121,126)", det.pred_mx == 121 and det.pred_my == 126,
        tostring(det.pred_mx) .. "," .. tostring(det.pred_my))
  check("on: back 40 (> out)", det.back == 40, det.back)
  check("on: trip 24 + 20 + 40 = 84", trip == 84, trip)

  C.BUILDER_POOL_RETURN_PREDICT_LIVE_ROUTE = false
  local so = m2a_state(21)
  local o2, t2, d2 = BP.lgm_trip(so, info_at(119, 126), 118, 128)
  check("off: src same, no_route", d2.src == "same" and d2.fallback == "no_route",
        tostring(d2.src) .. "/" .. tostring(d2.fallback))
  check("off: trip 24 + 20 + 24 = 68", o2 == 24 and t2 == 68, t2)
  C.BUILDER_POOL_RETURN_PREDICT_LIVE_ROUTE = saved
  C.BUILDER_POOL_RETURN_PREDICT_CHASE = savedc
end

-- -- 4. chase_back / lgm_trip with BUILDER_POOL_RETURN_PREDICT_CHASE --------
-- Grass: tank 12 WU/tick (21.33 ticks a square), man 16 (16 a square).
print("chase")
do
  local savedc = C.BUILDER_POOL_RETURN_PREDICT_CHASE
  check("CHASE default true (HELM)", C.BUILDER_POOL_RETURN_PREDICT_CHASE == true)
  check("keel: CHASE false", C.PRESETS.keel.BUILDER_POOL_RETURN_PREDICT_CHASE == false)
  check("mast: CHASE false", C.PRESETS.mast.BUILDER_POOL_RETURN_PREDICT_CHASE == false)
  local names = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do names[n] = true end
  check("C_NAMES has CHASE", names.BUILDER_POOL_RETURN_PREDICT_CHASE == true)

  -- Hand-built forecast: (0..20, 0), 256/12 ticks a square (grass). k = 2
  -- (square (1,0), the tank there at 21.33); he starts back at R = 30, when
  -- the tank is 8.67 x 12 = 104 WU past k, x = 1.406. Job (1,2): the old back
  -- leg is 2 squares, so back0 = 32 means 16 WU a tick, 128 means 4.
  local sq = 256 / 12
  local fc = { n = 21, x = {}, y = {}, t = {} }
  for i = 1, 21 do fc.x[i], fc.y[i], fc.t[i] = i - 1, 0, (i - 1) * sq end
  local st = { goal = { kind = "farm" } }
  -- Oracle: step the tank along y = 0 from x0 at vt WU a tick; caught on the
  -- first tick where his straight walk from (1,2) at vm is no longer.
  local function oracle(x0, vt, vm, xend)
    for i = 0, 400000 do
      local tau = i * 0.001
      local x = math.min(x0 + vt * tau / 256, xend)
      local w = 256 * math.sqrt((x - 1) ^ 2 + 4) / vm
      if w <= tau then return tau end
    end
  end
  local x0 = 1 + 104 / 256
  local b, how, cx = BP._chase_back(st, fc, 2, 30, 32, 1, 2)
  local want = oracle(x0, 12, 16, 20)
  check("grass: caught", how == "caught", how)
  check("grass: back = oracle", math.abs(b - want) < 0.01, b .. " vs " .. want)
  check("grass: square nearest the meeting point",
        math.abs(cx - (x0 + 12 * want / 256)) <= 0.5, cx)
  -- A slow walk back (4 WU a tick): the tank is paced to max(1, floor(0.7 x
  -- 4)) = 2 and he still catches it.
  local b2, how2 = BP._chase_back(st, fc, 2, 30, 128, 1, 2)
  local want2 = oracle(x0, 2, 4, 20)
  check("slow walk: paced to 2, caught", how2 == "caught" and math.abs(b2 - want2) < 0.01,
        how2 .. " " .. tostring(b2) .. " vs " .. tostring(want2))
  -- Road, a near capture (CAPTURE_FULL_SPEED, (10,0) within 10 squares of
  -- every square): tank 16 = man 16, not paced, never caught on a diagonal;
  -- short route (0..5, 0): the tank stops at (5,0) at (1024 - 104) / 16 =
  -- 57.5, he gets there at 16 x sqrt(20) = 71.55: "end", back 71.55.
  _G.get_terrain = function() return C.T_ROAD end
  local fs = { n = 6, x = {}, y = {}, t = {} }
  for i = 1, 6 do fs.x[i], fs.y[i], fs.t[i] = fc.x[i], 0, fc.t[i] end
  local near = { goal = { kind = "capture_base", mx = 10, my = 0 } }
  local b3, how3, cx3 = BP._chase_back(near, fs, 2, 30, 32, 1, 2)
  check("road, near capture: end at (5,0), back 16 x sqrt(20)",
        how3 == "end" and cx3 == 5 and math.abs(b3 - 16 * math.sqrt(20)) < 1e-6,
        how3 .. " " .. tostring(b3))
  -- Road, a farm trip: paced to floor(0.7 x 16) = 11, caught.
  local b4, how4 = BP._chase_back(st, fc, 2, 30, 32, 1, 2)
  local want4 = oracle(x0, 11, 16, 20)
  check("road, farm goal: paced to 11, caught", how4 == "caught" and math.abs(b4 - want4) < 0.01,
        how4 .. " " .. tostring(b4) .. " vs " .. tostring(want4))
  -- Road, a far capture (> CAPTURE_PICKUP_TILES): paced the same.
  local b5 = BP._chase_back({ goal = { kind = "capture_base", mx = 90, my = 0 } },
                            fc, 2, 30, 32, 1, 2)
  check("road, far capture: paced like a farm trip", math.abs(b5 - b4) < 1e-9, b5)
  _G.get_terrain = function() return 7 end

  -- lgm_trip, the M2A t=2154 case: chase priced on top of the old back 40.
  local out, trip, det = BP.lgm_trip(m2a_state(30), info_at(119, 126), 118, 128)
  check("lgm_trip chase: back_meet 40 (old back)", det.back_meet == 40, det.back_meet)
  check("lgm_trip chase: back > 40", det.back > 40, det.back)
  check("lgm_trip chase: trip = out + 20 + back", trip == out + 20 + det.back, trip)
  check("lgm_trip chase: how caught", det.chase == "caught", det.chase)
  C.BUILDER_POOL_RETURN_PREDICT_CHASE = false
  local _, t3, d3 = BP.lgm_trip(m2a_state(31), info_at(119, 126), 118, 128)
  check("CHASE off: trip 84, no chase", t3 == 84 and d3.chase == nil, t3)
  C.BUILDER_POOL_RETURN_PREDICT_CHASE = savedc
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
