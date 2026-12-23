-- =========================================================================
-- test_bod_lag_fix.lua -- standalone unit tests (2026-12-12) for the three
-- knobs from arena ex9_lag_on (-brain-lag-ms 100: the builder-out dodge
-- pushed the parked tank off its base shield park point, brain t=951-1006):
--   1. C.LGM_DISPATCH_KEEP_SEEN (danger.dispatch_done, init.lua's clear of
--      state._lgm_dispatch): kept until the builder is seen out on the
--      errand and back in; an order never seen acted on waits the view's
--      age (info.ping_ms) as well.
--   2. C.BUILDER_SIM_STUCK_BLESS: the walk home blesses a speed-0 square
--      under him (danger walk_home, fb_timeline's walk, and the C sim's
--      st.stuck_bless from bod_fill).
--   3. C.BUILDER_OUT_DODGE_SHIELD_HOLD (danger.builder_move_veto): no dodge
--      while the tank is parked on its base shield park point.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_bod_lag_fix.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
local function cap(...)
  local t = {}
  for i = 1, select("#", ...) do t[#t + 1] = tostring((select(i, ...))) end
  LOG[#LOG + 1] = table.concat(t, "")
end
package.loaded["print2"] = cap
_G.print2 = cap
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = function() return os.clock() * 1e6 end
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.KEY_SHOOT, _G.KEY_TURNLEFT, _G.KEY_TURNRIGHT = 0x01, 0x04, 0x08
_G.KEY_FASTER, _G.KEY_SLOWER = 0x10, 0x20
_G.get_terrain = function() return 7 end
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.OBJECT_HOSTILE = 1
if not math.atan2 then math.atan2 = function(y, x) return math.atan(y, x) end end

local C = require("constants")
local danger = require("danger")

local pass, fail = 0, 0
local function check(name, ok, got)
  if ok then
    pass = pass + 1
    print("  ok   " .. name)
  else
    fail = fail + 1
    print("  FAIL " .. name .. (got ~= nil and ("  (got " .. tostring(got) .. ")") or ""))
  end
end
local function count(pat)
  local n = 0
  for _, l in ipairs(LOG) do if l:match(pat) then n = n + 1 end end
  return n
end

-- The ex9 layout: the base (102,131), the wall he just built (101,131).
local WALL_MX, WALL_MY = 101, 131
local PAD_MX, PAD_MY = 102, 131
local function speed_wall(mx, my)
  if mx == WALL_MX and my == WALL_MY then return 0 end
  return 16
end

print("1. knobs")
do
  for _, k in ipairs({ "LGM_DISPATCH_KEEP_SEEN", "BUILDER_SIM_STUCK_BLESS",
                       "BUILDER_OUT_DODGE_SHIELD_HOLD" }) do
    check(k .. " on (HELM)", C[k] == true, C[k])
    check(k .. " PRESETS.mast off", C.PRESETS.mast[k] == false, C.PRESETS.mast[k])
    check(k .. " PRESETS.keel off", C.PRESETS.keel[k] == false, C.PRESETS.keel[k])
    for name, p in pairs(C.PRESETS) do
      if type(p) == "table" and name:match("^keel") then
        check(k .. " preset " .. name .. " off", p[k] == false, p[k])
      end
    end
  end
end

print("2. LGM_DISPATCH_KEEP_SEEN: dispatch_done")
do
  local D = require("quick_repair").lag_d({})
  local function st(seen)
    return { _lgm_dispatch = { tick = 951, x = WALL_MX, y = WALL_MY },
             _fire_block = { own = { seen_out = seen } } }
  end
  local lag = { ping_ms = 100 }   -- (100 + 10) / 20 = 5, the view's age 2
  local nolag = { ping_ms = 0 }
  check("no record: done", danger.dispatch_done({}, lag, 960) == true)
  -- Knob off: the old clear, 1 + D thinks after the order.
  C.LGM_DISPATCH_KEEP_SEEN = false
  check("off: kept at 951 + 1 + D", danger.dispatch_done(st(nil), lag, 951 + 1 + D) == false)
  check("off: cleared at 951 + 2 + D (the ping is not read)",
        danger.dispatch_done(st(nil), lag, 951 + 2 + D) == true)
  check("off: seen out and back does not matter", danger.dispatch_done(st(951), lag, 952) == false)
  C.LGM_DISPATCH_KEEP_SEEN = true
  -- On, not seen out yet: the view's age (2 thinks at 100 ms) on top.
  check("on, ping 100: kept at 951 + 2 + D (the old clear)",
        danger.dispatch_done(st(nil), lag, 951 + 2 + D) == false)
  check("on, ping 100: kept at 951 + 3 + D", danger.dispatch_done(st(nil), lag, 951 + 3 + D) == false)
  check("on, ping 100: kept at 951 + 1 + D + 2", danger.dispatch_done(st(nil), lag, 951 + 1 + D + 2) == false)
  check("on, ping 100, never seen out: cleared at 951 + 2 + D + 2",
        danger.dispatch_done(st(nil), lag, 951 + 2 + D + 2) == true)
  check("on, ping 0: the old clear", danger.dispatch_done(st(nil), nolag, 951 + 2 + D) == true
        and danger.dispatch_done(st(nil), nolag, 951 + 1 + D) == false)
  check("on, no ping field: the old clear", danger.dispatch_done(st(nil), {}, 951 + 2 + D) == true)
  -- Seen out on this errand, now in the tank: he is back, clear at once.
  check("on: seen out and back in: cleared", danger.dispatch_done(st(951), lag, 953) == true)
  -- Seen out on an older errand only: not this one.
  check("on: seen out on the last errand only: kept", danger.dispatch_done(st(940), lag, 954) == false)
  -- Probe run (ex9_lag_on, brain t): order 951, seen out 956 (MOVING then,
  -- so the clear is not asked). The record lives through 955.
  check("probe: kept through 955", danger.dispatch_done(st(nil), lag, 955) == (D + 1 + 2 < 4))
end

print("3. BUILDER_SIM_STUCK_BLESS: walk_home (Lua mirror of lgmReturnStepCore)")
do
  local saved = rawget(_G, "cpf_lgm_man_speed")
  _G.cpf_lgm_man_speed = speed_wall
  local x0, y0 = WALL_MX * 256 + 128, WALL_MY * 256 + 128
  local tx, ty = PAD_MX * 256 + 128, PAD_MY * 256 + 60
  local RET = danger._RET
  C.BUILDER_SIM_STUCK_BLESS = false
  local n, k = danger._walk_home(x0, y0, 0, 40, -1, -1, 0, nil, tx, ty, false, 16, 16)
  check("off, no blessed square: he never gets home", k == nil, k)
  check("off: he stays on the wall square", n == 40 and RET[2 * n - 1] == x0 and RET[2 * n] == y0,
        n and RET[2 * n - 1])
  C.BUILDER_SIM_STUCK_BLESS = true
  n, k = danger._walk_home(x0, y0, 0, 40, -1, -1, 0, nil, tx, ty, false, 16, 16)
  check("on: he walks off the wall and gets home", k ~= nil and k <= 20, k)
  check("on: his first step leaves the wall square's middle",
        n >= 1 and (RET[1] ~= x0 or RET[2] ~= y0), n)
  -- With his job square blessed (the dispatch kept), on and off agree.
  C.BUILDER_SIM_STUCK_BLESS = false
  local n1, k1 = danger._walk_home(x0, y0, 0, 40, WALL_MX, WALL_MY, 0, nil, tx, ty, false, 16, 16)
  C.BUILDER_SIM_STUCK_BLESS = true
  local n2, k2 = danger._walk_home(x0, y0, 0, 40, WALL_MX, WALL_MY, 0, nil, tx, ty, false, 16, 16)
  check("job square blessed: on == off", n1 == n2 and k1 == k2 and k1 ~= nil, tostring(k1) .. "/" .. tostring(k2))
  -- Off the blessed square the bless ends: he may not walk back onto it.
  local saved2 = _G.cpf_lgm_man_speed
  _G.cpf_lgm_man_speed = function(mx, my)
    if mx == WALL_MX and my == WALL_MY then return 0 end
    if mx == WALL_MX + 1 then return 0 end           -- a wall east of him too
    return 16
  end
  -- The tank north-east: his y step (north) is free, the x step is not.
  n, k = danger._walk_home(x0, y0, 0, 30, -1, -1, 0, nil, (WALL_MX + 1) * 256 + 128,
                           (WALL_MY - 2) * 256 + 128, false, 16, 16)
  local left, back = false, false
  for i = 1, n do
    local on = bit.rshift(RET[2 * i - 1], 8) == WALL_MX and bit.rshift(RET[2 * i], 8) == WALL_MY
    if not on then left = true elseif left then back = true end
  end
  check("on: he leaves the wall square", left, n)
  check("on: once off the wall square he does not step back on it", not back)
  _G.cpf_lgm_man_speed = saved2
  _G.cpf_lgm_man_speed = saved
end

print("4. BUILDER_SIM_STUCK_BLESS: the walk-path sim (fb_timeline back) and the C run's input")
do
  local saved_sp = rawget(_G, "cpf_lgm_man_speed")
  local saved_wp = rawget(_G, "cpf_lgm_walk_path_wu")
  _G.cpf_lgm_man_speed = speed_wall
  local ARGS = nil
  _G.cpf_lgm_walk_path_wu = function(sx, sy, mx, my, bx, by, n, stuck, out)
    ARGS = { mx = mx, my = my, bx = bx, by = by }
    return 0
  end
  local now = 1000
  local state = { _fire_block = { own = { hist_tick = now, hist = {} } } }
  local info = { man_status = C.LGM_MOVING, man_x = WALL_MX * 256 + 128, man_y = WALL_MY * 256 + 128,
                 tankx = PAD_MX * 256 + 128, tanky = PAD_MY * 256 + 60, objects = {}, rules = {} }
  C.BUILDER_SIM_STUCK_BLESS = false
  danger.own_builder_timeline(state, info, now, 20)
  check("off: the walk home blesses the tank's square (old)",
        ARGS and ARGS.bx == PAD_MX and ARGS.by == PAD_MY, ARGS and (ARGS.bx .. "," .. ARGS.by))
  C.BUILDER_SIM_STUCK_BLESS = true
  ARGS = nil
  danger.own_builder_timeline(state, info, now, 20)
  check("on: the walk home blesses the wall square under him",
        ARGS and ARGS.bx == WALL_MX and ARGS.by == WALL_MY, ARGS and (ARGS.bx .. "," .. ARGS.by))
  check("on: the walk still goes to the tank", ARGS and ARGS.mx == PAD_MX and ARGS.my == PAD_MY)
  -- He stands on grass: no change.
  info.man_x = (WALL_MX - 1) * 256 + 128
  ARGS = nil
  danger.own_builder_timeline(state, info, now, 20)
  check("on, on grass: the old bless", ARGS and ARGS.bx == PAD_MX and ARGS.by == PAD_MY)
  info.man_x = WALL_MX * 256 + 128
  -- bod_fill: the C run gets st.stuck_bless; "back" with no record leaves
  -- bless_x / bless_y at 0, so the C walk home decides.
  local world = { pills = {}, bases = {}, pill_at = {}, base_at = {} }
  local ok, err = pcall(danger._bod_fill, {}, world, info, now, 100)
  local st = danger._BOD_ST
  check("bod_fill runs", ok, err)
  check("on: st.stuck_bless = 1, no blessed square", st.stuck_bless == 1 and st.bless_x == 0 and st.phase == 2,
        tostring(st.stuck_bless) .. " " .. tostring(st.bless_x))
  C.BUILDER_SIM_STUCK_BLESS = false
  pcall(danger._bod_fill, {}, world, info, now, 100)
  check("off: st.stuck_bless = 0", st.stuck_bless == 0, st.stuck_bless)
  C.BUILDER_SIM_STUCK_BLESS = true
  _G.cpf_lgm_man_speed = saved_sp
  _G.cpf_lgm_walk_path_wu = saved_wp
end

print("5. BUILDER_OUT_DODGE_SHIELD_HOLD: builder_move_veto")
do
  local CALLS = {}
  danger._bod_eval_hook = function(cand)
    CALLS[#CALLS + 1] = cand.name
    if cand.name == "plan" then return { t = 30, how = "pill" }, 0 end
    return nil, 0
  end
  local function info_on(mx, my)
    return { man_status = C.LGM_MOVING, man_x = WALL_MX * 256 + 128, man_y = WALL_MY * 256 + 128,
             tankx = mx * 256 + 128, tanky = my * 256 + 83, objects = {} }
  end
  local function run(goal, info)
    for i = #CALLS, 1, -1 do CALLS[i] = nil end
    LOG = {}
    local st = { _capacity = { bo_resim_iv = 5 }, _lgm_dispatch = { tick = 951, x = WALL_MX, y = WALL_MY } }
    danger.builder_move_veto(st, {}, info, goal, 960, nil)
    st._bo_keys = { name = "straight", turn = 0, accel = 1, until_t = 999 }
    local r = danger.builder_move_veto(st, {}, info, goal, 965, nil)
    return st, r
  end
  local function goal_parked()
    return { kind = "refuel_at_base", target_id = 3, mx = PAD_MX, my = PAD_MY,
             _bsc_park = { bmx = PAD_MX, bmy = PAD_MY }, _bsc_arrived = true }
  end
  check("on_shield_park: parked", danger.on_shield_park(info_on(PAD_MX, PAD_MY), goal_parked()) == true)
  local st, r = run(goal_parked(), info_on(PAD_MX, PAD_MY))
  check("on, parked: no sim run", #CALLS == 0, table.concat(CALLS, ","))
  check("on, parked: held keys dropped, no veto", st._bo_keys == nil and r == false)
  if HAS_PRINT2 then
    check("on, parked: one shield_hold line", count("^BUILDER_RESIM t=965 why=every goal=refuel_at_base#3 shield_hold$") == 1,
          LOG[1])
  end
  -- Not arrived yet: the dodge runs.
  local g = goal_parked(); g._bsc_arrived = nil
  st = run(g, info_on(PAD_MX, PAD_MY))
  check("on, not arrived: the dodge runs", #CALLS >= 1 and CALLS[1] == "plan", table.concat(CALLS, ","))
  -- Shoved off the base: the dodge runs.
  st = run(goal_parked(), info_on(PAD_MX + 1, PAD_MY))
  check("on, off the base: the dodge runs", #CALLS >= 1 and CALLS[1] == "plan")
  -- No park point live (no base shield plan): the dodge runs.
  g = goal_parked(); g._bsc_park = nil
  st = run(g, info_on(PAD_MX, PAD_MY))
  check("on, no park point: the dodge runs", #CALLS >= 1)
  -- Knob off: the dodge runs on the park point too.
  C.BUILDER_OUT_DODGE_SHIELD_HOLD = false
  st = run(goal_parked(), info_on(PAD_MX, PAD_MY))
  check("off, parked: the dodge runs", #CALLS >= 1 and CALLS[1] == "plan", table.concat(CALLS, ","))
  check("off, parked: an input is held", st._bo_keys ~= nil and st._bo_keys.name == "straight",
        st._bo_keys and st._bo_keys.name)
  C.BUILDER_OUT_DODGE_SHIELD_HOLD = true
  danger._bod_eval_hook = nil
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
