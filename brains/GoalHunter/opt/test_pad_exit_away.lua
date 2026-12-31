-- =========================================================================
-- test_pad_exit_away.lua -- standalone unit tests (2026-12-11) for
-- C.PAD_EXIT_AWAY (base_shield_v2.lua M.exit_mark, M.exit_steer; armed by
-- M.leave, run from steering.lua M.steer).
--
-- Arena ex14_iv42_on (combined 47d877ded): pad (102,131), shield pill
-- (101,132) south-west, the tank on the pad heading 191 (west). After
-- BASE_SHIELD_SUSTAIN leave at t=605 the route went east (next square
-- (103,131)); steer_core turned left (through south, across the pill) and
-- drove forward while it turned: the first move went west into (101,131).
--   1. knob: on by default, off in KEEL, every keel_* preset and MAST.
--   2. M.leave arms the exit (until = now + exit_gt), logs PAD_EXIT_START
--      once; knob off or no S: no mark.
--   3. the ex14 start: facing the pill, no throttle, brake, turn right.
--   4. a small drive model of the ex14 exit: with exit_steer no think
--      moves the tank closer to the pill; without it (old keys) the first
--      move is toward the pill.
--   5. the route's next square toward the pill: straight away from it.
--   6. route keys pass when they move away; a long-way turn goes short.
--   7. the exit ends: out of range, time, goal on the pill, dead.
--   8. steering.lua calls it before the cliff masks, behind the knob.
-- Run from this directory with the LuaJIT built beside the game:
--   D:/Development/winbolo-combined/build/_deps/luajit_src-src/src/luajit.exe test_pad_exit_away.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, ...)
    local t = {}
    for i = 1, select("#", ...) do t[#t + 1] = tostring((select(i, ...))) end
    LOG[#LOG + 1] = table.concat(t)
  end })

_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.BRAIN_DEBUG_MODE = true
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.KIND_NORMAL = 0
_G.KEY_SHOOT, _G.KEY_TURNLEFT, _G.KEY_TURNRIGHT = 0x01, 0x04, 0x08
_G.KEY_FASTER, _G.KEY_SLOWER = 0x10, 0x20
_G.cpf_estimate_tank_travel_ticks = function() return 40 end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.cpf_cost_to = _G.cpf_cost_to or function() return 1e30 end
_G.cpf_set_config = _G.cpf_set_config or function() end
_G.get_terrain = function() return 11 end
setmetatable(_G, { __index = function(_, k)
  if k == "wsim_run" then return function() return {} end end
  if type(k) == "string" and k:match("^wsim_") then return function() return nil end end
end })

local bit  = require("bitcompat")
local C    = require("constants")
local U    = require("util")
local BSV2 = require("base_shield_v2")
local LP   = require("live_physics")

local pass, fail = 0, 0
local function check(name, ok, got)
  if ok then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print("  FAIL " .. name .. "   (got " .. tostring(got) .. ")") end
end
local function log_count(pat)
  local n = 0
  for i = 1, #LOG do if LOG[i]:find(pat) then n = n + 1 end end
  return n
end
local function has(k, m) return bit.band(k, m) ~= 0 end

local PAD_X, PAD_Y, PILL_X, PILL_Y = 102, 131, 101, 132
local NOW = 605
BSV2.shield_left = function() return 0, nil end
local X = LP.context({}, {})
local K0 = C.PAD_EXIT_AWAY

local function mk_S()
  return { bmx = PAD_X, bmy = PAD_Y, pill = { mx = PILL_X, my = PILL_Y },
           walls = { { mx = 101, my = 131 } }, v2 = { iv = 42, f1 = NOW } }
end
local function mk_info(dir, spd)
  return { tankx = PAD_X * 256 + 128, tanky = PAD_Y * 256 + 128, tank_angle = dir,
           direction = math.floor(dir + 0.5) % 256, speed = spd or 0, armour = 10,
           shells = 2, man_status = C.LGM_INTANK, player_number = 0 }
end
local function armed(info)
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local st = { tick = NOW }
  C.PAD_EXIT_AWAY = true
  BSV2.leave(st, PAD_X, PAD_Y, "no_rebuild", NOW, mk_S(), info or mk_info(191, 8), X)
  return st
end

print("1. knob")
check("on by default (HELM)", K0 == true, K0)
check("MAST off", C.PRESETS.mast.PAD_EXIT_AWAY == false, C.PRESETS.mast.PAD_EXIT_AWAY)
for name, p in pairs(C.PRESETS) do
  if type(name) == "string" and name:match("^keel") and type(p) == "table" then
    check("preset " .. name .. " off", p.PAD_EXIT_AWAY == false, p.PAD_EXIT_AWAY)
  end
end

print("2. M.leave arms the exit")
do
  local st = armed()
  local P = st._pad_exit
  check("mark set", P ~= nil)
  local e = BSV2.exit_estimate({ tick = NOW }, mk_info(191, 8), mk_S(), NOW, X, nil)
  check("until = now + exit_gt", P and P.until_t == NOW + e.exit_gt, P and P.until_t)
  check("pill and pad kept", P and P.pmx == PILL_X and P.pmy == PILL_Y and P.bmx == PAD_X and P.bmy == PAD_Y)
  if HAS_PRINT2 then
    check("PAD_EXIT_START logged", log_count("^PAD_EXIT_START t=605 pad=%(102,131%) pill=%(101,132%) exit_gt=") == 1, LOG[#LOG])
  end
  BSV2.leave(st, PAD_X, PAD_Y, "no_rebuild", NOW + 1, mk_S(), mk_info(190, 8), X)
  check("a second leave tick keeps the first mark", st._pad_exit == P and st._pad_exit.t == NOW)
  if HAS_PRINT2 then
    check("logged once", log_count("^PAD_EXIT_START") == 1, log_count("^PAD_EXIT_START"))
  end
  C.PAD_EXIT_AWAY = false
  local s2 = { tick = NOW }
  BSV2.leave(s2, PAD_X, PAD_Y, "no_rebuild", NOW, mk_S(), mk_info(191, 8), X)
  check("knob off: no mark", s2._pad_exit == nil)
  C.PAD_EXIT_AWAY = true
  local s3 = { tick = NOW }
  BSV2.leave(s3, PAD_X, PAD_Y, "no_rebuild", NOW)
  check("old call (no S): no mark", s3._pad_exit == nil)
end

print("3. ex14 start: facing the pill")
do
  local st = armed()
  st._steer_lx, st._steer_ly = 103, 131          -- the route's next square, east
  st._uturn = { side = -1, t = NOW }
  local goal = { kind = "explore", mx = 110, my = 130 }
  local route = bit.bor(KEY_FASTER, KEY_TURNLEFT)  -- what steer_core sent at t=606
  local k = BSV2.exit_steer(st, mk_info(191, 8), goal, route, 0)
  check("no throttle", not has(k, KEY_FASTER), k)
  check("brake (rolling at 8)", has(k, KEY_SLOWER), k)
  check("turn right (away from the pill side)", has(k, KEY_TURNRIGHT) and not has(k, KEY_TURNLEFT), k)
  check("u-turn latch dropped", st._uturn == nil)
  if HAS_PRINT2 then
    check("PAD_EXIT_STEER mode=pivot_right logged", log_count("^PAD_EXIT_STEER t=605 mode=pivot_right .* want=64 pill_bearing=160") == 1, LOG[#LOG])
  end
  local k2 = BSV2.exit_steer(st, mk_info(191, 0), goal, route, 0)
  check("standing still: no brake key either", not has(k2, KEY_SLOWER) and not has(k2, KEY_FASTER), k2)
  if HAS_PRINT2 then
    check("mode logged on change only", log_count("^PAD_EXIT_STEER") == 1)
  end
end

-- A small drive model: each think, the turn key turns 4 brads, FASTER adds
-- 4 to the speed (to 48), SLOWER takes 4 off, the tank moves speed / 4 wu
-- along its heading. Route keys: steer_core's, turn by the u-turn latch
-- while the error is 80 or more, else the short way, FASTER always (the
-- target is 8 squares off: no turn speed cap).
local function drive(with_exit, thinks)
  local st = armed()
  local goal = { kind = "explore", mx = 110, my = 130 }
  local tx, ty = PAD_X * 256 + 128, PAD_Y * 256 + 128
  local dir, spd = 191, 8
  local pcx, pcy = PILL_X * 256 + 128, PILL_Y * 256 + 128
  local function dist() return math.sqrt((tx - pcx) ^ 2 + (ty - pcy) ^ 2) end
  local d0, closer, first_mx, gas_closer = dist(), 0, nil, 0
  local latch = -1
  for i = 1, thinks do
    st.tick = NOW + i
    st._steer_lx, st._steer_ly = 103, 131
    local want = U.aim_at_f and U.aim_at_f(tx, ty, 103 * 256 + 128, 131 * 256 + 128)
                 or (math.atan2(103 * 256 + 128 - tx, -(131 * 256 + 128 - ty)) * 256 / C.TWO_PI) % 256
    local corr = U.adiff(math.floor(dir + 0.5) % 256, math.floor(want + 0.5) % 256)
    local side
    if st._uturn == nil then latch = nil end
    if latch and math.abs(corr) >= 80 then side = latch
    else side = corr >= 0 and 1 or -1; latch = math.abs(corr) > 96 and side or nil end
    st._uturn = latch and { side = latch, t = st.tick } or nil
    local keys = bit.bor(KEY_FASTER, side > 0 and KEY_TURNRIGHT or KEY_TURNLEFT)
    if corr == 0 then keys = KEY_FASTER end
    local info = { tankx = math.floor(tx), tanky = math.floor(ty), tank_angle = dir,
                   direction = math.floor(dir + 0.5) % 256, speed = spd, armour = 10 }
    if with_exit and st._pad_exit then keys = BSV2.exit_steer(st, info, goal, keys, 0) end
    if has(keys, KEY_TURNRIGHT) then dir = (dir + 4) % 256 end
    if has(keys, KEY_TURNLEFT) then dir = (dir - 4) % 256 end
    if has(keys, KEY_FASTER) then spd = math.min(48, spd + 4) end
    if has(keys, KEY_SLOWER) then spd = math.max(0, spd - 4) end
    local before = dist()
    local a = dir * C.TWO_PI / 256
    tx, ty = tx + math.sin(a) * spd / 4, ty - math.cos(a) * spd / 4
    if dist() < before - 1e-6 then
      closer = closer + 1
      if has(keys, KEY_FASTER) then gas_closer = gas_closer + 1 end
    end
    local mx, my = math.floor(tx / 256), math.floor(ty / 256)
    if not first_mx and (mx ~= PAD_X or my ~= PAD_Y) then first_mx = string.format("(%d,%d)", mx, my) end
  end
  return closer, first_mx, dist() - d0, gas_closer
end

print("4. drive model of the ex14 exit")
do
  local PILLSIDE = { ["(101,131)"] = true, ["(101,132)"] = true, ["(102,132)"] = true }
  local closer, first, gain, gas = drive(false, 60)
  check("old keys: throttle thinks that step toward the pill", gas > 0, gas)
  check("old keys: first square off the pad is on the pill side", PILLSIDE[first], first)
  closer, first, gain, gas = drive(true, 60)
  check("exit_steer: no throttle think steps toward the pill", gas == 0, gas)
  check("exit_steer: only the brake roll steps toward the pill (1 think)", closer <= 1, closer)
  check("exit_steer: first square off the pad is not toward the pill",
        first ~= "(101,131)" and first ~= "(101,132)" and first ~= "(102,132)" and first ~= "(101,130)" and first ~= "(103,132)",
        first)
  check("exit_steer: farther from the pill after 60 thinks", gain > 0, gain)
end

print("5. route toward the pill: straight away")
do
  local st = armed()
  st._steer_lx, st._steer_ly = 99, 134             -- past the pill, south-west
  local goal = { kind = "explore", mx = 95, my = 137 }
  -- facing north-east (32): away from the pill, route behind it
  local k = BSV2.exit_steer(st, mk_info(32, 16), goal, bit.bor(KEY_FASTER, KEY_TURNLEFT), 0)
  check("drive (FASTER) on the exit bearing", has(k, KEY_FASTER) and not has(k, KEY_SLOWER), k)
  check("already on it (32): no turn", not has(k, KEY_TURNLEFT) and not has(k, KEY_TURNRIGHT), k)
  if HAS_PRINT2 then
    check("mode straight_away", log_count("mode=straight_away") == 1, LOG[#LOG])
  end
  k = BSV2.exit_steer(st, mk_info(10, 16), goal, bit.bor(KEY_FASTER, KEY_TURNLEFT), 0)
  check("facing 10: turn right to 32", has(k, KEY_TURNRIGHT) and not has(k, KEY_TURNLEFT), k)
end

print("6. route keys")
do
  local st = armed()
  st._steer_lx, st._steer_ly = 102, 128             -- north
  local goal = { kind = "explore", mx = 102, my = 120 }
  local keys = bit.bor(KEY_FASTER, KEY_TURNRIGHT)
  local k = BSV2.exit_steer(st, mk_info(0, 16), goal, keys, 3)
  check("moving away: the route's keys pass", k == keys, k)
  if HAS_PRINT2 then
    check("mode route", log_count("mode=route ") == 1, LOG[#LOG])
  end
  st._steer_lx, st._steer_ly = 106, 131             -- east; facing north = 64 to the right
  st._uturn = { side = -1, t = NOW }
  k = BSV2.exit_steer(st, mk_info(0, 16), goal, bit.bor(KEY_FASTER, KEY_TURNLEFT), 0)
  check("a long-way left turn goes right", has(k, KEY_TURNRIGHT) and not has(k, KEY_TURNLEFT), k)
  check("  ... throttle kept", has(k, KEY_FASTER), k)
  check("  ... latch dropped", st._uturn == nil)
end

print("7. the exit ends")
do
  local st = armed()
  local inf = mk_info(32, 16)
  inf.tankx, inf.tanky = (PAD_X + 9) * 256, (PAD_Y - 6) * 256
  local k = BSV2.exit_steer(st, inf, { kind = "explore", mx = 120, my = 120 }, KEY_FASTER, 0)
  check("out of range: ends, keys pass", st._pad_exit == nil and k == KEY_FASTER, k)
  if HAS_PRINT2 then
    check("PAD_EXIT_END why=out_of_range", log_count("^PAD_EXIT_END t=605 .*why=out_of_range") == 1, LOG[#LOG])
  end
  st = armed()
  st.tick = st._pad_exit.until_t + 1
  BSV2.exit_steer(st, mk_info(191, 0), { kind = "explore", mx = 110, my = 130 }, KEY_FASTER, 0)
  if HAS_PRINT2 then
    check("time over: ends", st._pad_exit == nil and log_count("why=time") == 1)
  end
  st = armed()
  BSV2.exit_steer(st, mk_info(191, 0), { kind = "attack_pill", mx = PILL_X, my = PILL_Y }, KEY_FASTER, 0)
  if HAS_PRINT2 then
    check("goal is the pill: ends", st._pad_exit == nil and log_count("why=goal_on_pill") == 1)
  end
  st = armed()
  local d = mk_info(191, 0); d.dead = true
  BSV2.exit_steer(st, d, nil, nil, nil)
  if HAS_PRINT2 then
    check("dead: ends", st._pad_exit == nil and log_count("why=dead") == 1)
  end
end

print("8. steering.lua hook")
do
  local f = io.open("steering.lua", "r")
  local src = f:read("*a"); f:close()
  local a = src:find('if C.PAD_EXIT_AWAY and state._pad_exit then', 1, true)
  local b = src:find('require("base_shield_v2").exit_steer(state, info, goal, keys, taps)', 1, true)
  local c = src:find('if C.CLIFF_STOP_MASK_ALL_GOALS and keys and not info.inboat then', 1, true)
  check("knob-gated call in M.steer", a and b and a < b, tostring(a) .. "/" .. tostring(b))
  check("before the cliff masks", b and c and b < c, tostring(b) .. "/" .. tostring(c))
end

C.PAD_EXIT_AWAY = K0
print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
