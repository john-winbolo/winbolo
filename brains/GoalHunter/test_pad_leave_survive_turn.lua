-- =========================================================================
-- test_pad_leave_survive_turn.lua -- standalone unit tests (2026-12-11) for
-- C.PAD_LEAVE_SURVIVE_TURN (base_shield_v2.lua M.exit_estimate,
-- M.leave_hold; the builder.lua leave verdict and refuel_angry_move.lua
-- M.step use it). Andrew picked option A: leave only if the tank can
-- survive the turn.
--
-- Layout (arena ex11_iv42): pad (102,131), shield pill (101,132) (south-
-- west), front wall (101,131). The tank sits on the pad centre heading 191
-- (west). The exit away from the pill is north-east (32 brads): a 97 brad
-- turn = 3 ramp thinks + ceil(96.25 / 2) = 52 thinks. Out of range at
-- 2048 - 362 = 1686 wu; the travel estimator is stubbed (TRAVEL).
-- Pill interval 42, last fire 10 thinks ago: fires at now+32, now+74, ...
--   1. knob: on by default, off in KEEL, keel_focus and MAST.
--   2. M.exit_estimate: turn, drive, fires, wall absorb, hits.
--   3. M.leave_hold, base shield leave: armour short -> hold; enough ->
--      go; no front wall / base too low / full armour -> go (no gain);
--      knob off -> go, no log. Logs on change only.
--   4. angry-pill move (refuel_angry_move M.step): short -> stays (no
--      block, no pin); enough -> leaves; knob off -> leaves.
--   5. builder.lua calls leave_hold before BSV2.leave, enemy_tank exempt.
-- Run from this directory with the LuaJIT built beside the game:
--   D:/Development/winbolo-combined/build/_deps/luajit_src-src/src/luajit.exe test_pad_leave_survive_turn.lua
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
local TRAVEL = 40
local TRAVEL_ARGS
_G.cpf_estimate_tank_travel_ticks = function(sx, sy, dx, dy)
  TRAVEL_ARGS = { sx, sy, dx, dy }
  return TRAVEL
end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.cpf_cost_to = _G.cpf_cost_to or function() return 1e30 end
_G.cpf_set_config = _G.cpf_set_config or function() end
_G.cpf_dijkstra_lookup_by_kind = _G.cpf_dijkstra_lookup_by_kind or function() return 1e30 end
_G.cpf_dijkstra_next_step = _G.cpf_dijkstra_next_step or function() return nil end
_G.cpf_dijkstra_trace_path_by_kind = _G.cpf_dijkstra_trace_path_by_kind or function() return nil end
_G.get_terrain = function() return 11 end   -- refuel base everywhere (turn rule 1)
setmetatable(_G, { __index = function(_, k)
  if k == "wsim_run" then return function() return {} end end
  if type(k) == "string" and k:match("^wsim_") then return function() return nil end end
end })

local C    = require("constants")
local U    = require("util")
local BSV2 = require("base_shield_v2")
local RAM  = require("refuel_angry_move")
local LP   = require("live_physics")

local pass, fail = 0, 0
local function check(name, ok, got)
  if ok then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print("  FAIL " .. name .. "   (got " .. tostring(got) .. ")") end
end
local function log_has(pat)
  for i = #LOG, 1, -1 do if LOG[i]:find(pat, 1, true) then return LOG[i] end end
  return nil
end
local function log_count(pat)
  local n = 0
  for i = 1, #LOG do if LOG[i]:find(pat, 1, true) then n = n + 1 end end
  return n
end

local PAD_X, PAD_Y, PILL_X, PILL_Y = 102, 131, 101, 132
local NOW = 600
-- Front wall control: shield_left is stubbed (its own tests cover it).
local LEFT, FRONT = 1, PAD_Y * 256 + PILL_X
BSV2.shield_left = function() return LEFT, FRONT end

local function mk_S()
  return { bmx = PAD_X, bmy = PAD_Y, pill = { mx = PILL_X, my = PILL_Y },
           walls = { { mx = 101, my = 131 } }, v2 = { iv = 42, f1 = NOW - 10 } }
end
local function mk_info(arm)
  return { tankx = PAD_X * 256 + 128, tanky = PAD_Y * 256 + 128, tank_angle = 191,
           direction = 191, armour = arm, shells = 40, man_status = C.LGM_INTANK,
           player_number = 0 }
end
local X = LP.context({}, {})
local K0 = C.PAD_LEAVE_SURVIVE_TURN

print("1. knob")
check("on by default (HELM)", K0 == true, K0)
check("KEEL off", C.PRESETS.keel.PAD_LEAVE_SURVIVE_TURN == false, C.PRESETS.keel.PAD_LEAVE_SURVIVE_TURN)
check("keel_focus off", C.PRESETS.keel_focus.PAD_LEAVE_SURVIVE_TURN == false,
      C.PRESETS.keel_focus.PAD_LEAVE_SURVIVE_TURN)
check("MAST off", C.PRESETS.mast.PAD_LEAVE_SURVIVE_TURN == false, C.PRESETS.mast.PAD_LEAVE_SURVIVE_TURN)
for name, p in pairs(C.PRESETS) do
  if type(name) == "string" and name:match("^keel") and type(p) == "table" then
    check("preset " .. name .. " off", p.PAD_LEAVE_SURVIVE_TURN == false, p.PAD_LEAVE_SURVIVE_TURN)
  end
end

print("2. M.exit_estimate")
do
  local st = { tick = NOW }
  local e = BSV2.exit_estimate(st, mk_info(4), mk_S(), NOW, X, nil)
  check("turn 97 brads", math.floor(e.turn_brads + 0.5) == 97, e.turn_brads)
  check("turn_gt 52 (3 ramp + 49)", e.turn_gt == 52, e.turn_gt)
  check("out of range at 1686 wu", math.abs(e.dout - 1686) < 1, e.dout)
  check("drive = the travel estimate", e.drive_gt == TRAVEL, e.drive_gt)
  -- exit point (102.5 + 1686/256/sqrt2, 131.5 - ...) = (107.1, 126.9)
  check("travel to the exit square (107,126)",
        TRAVEL_ARGS[1] == PAD_X and TRAVEL_ARGS[2] == PAD_Y and TRAVEL_ARGS[3] == 107 and TRAVEL_ARGS[4] == 126,
        table.concat(TRAVEL_ARGS, ","))
  check("exit_gt 92", e.exit_gt == 92, e.exit_gt)
  check("fires 2 (now+32, now+74)", e.fires == 2, e.fires)
  check("wall takes the turn's 1 fire", e.absorbed == 1, e.absorbed)
  check("hits 1", e.hits == 1, e.hits)
  check("dmg 5", e.dmg == 5, e.dmg)
  LEFT, FRONT = 0, nil
  e = BSV2.exit_estimate(st, mk_info(4), mk_S(), NOW, X, nil)
  check("no front wall: hits 2", e.hits == 2 and e.absorbed == 0, e.hits)
  LEFT, FRONT = 1, PAD_Y * 256 + PILL_X
  local S = mk_S(); S.v2.f1 = nil
  e = BSV2.exit_estimate(st, mk_info(4), S, NOW, X, nil)
  check("no fire seen: one now (now, now+42, now+84) = 3 fires", e.fires == 3, e.fires)
  TRAVEL = -1
  e = BSV2.exit_estimate(st, mk_info(4), mk_S(), NOW, X, nil)
  check("blocked line: 1686 wu at speed_road 16 = 106", e.drive_gt == 106, e.drive_gt)
  TRAVEL = 40
  e = BSV2.exit_estimate(st, mk_info(4), mk_S(), NOW, X, { mx = 110, my = PAD_Y })
  check("dest east: 127 brad turn = 3 + 64 = 67", e.turn_gt == 67, e.turn_gt)
  check("dest east: dout = sqrt(2048^2 - 256^2) - 256", math.abs(e.dout - (math.sqrt(2048 ^ 2 - 256 ^ 2) - 256)) < 1, e.dout)
  local inf = mk_info(4); inf.tank_angle = 32
  e = BSV2.exit_estimate(st, inf, mk_S(), NOW, X, nil)
  check("already facing away: no turn", e.turn_gt == 0, e.turn_gt)
end

print("3. M.leave_hold (base shield leave)")
do
  local st = { tick = NOW }
  local BARM = 30   -- raw base armour, over BSV2_BASE_GIVE_MIN
  LOG = {}
  check("armour 4 < 1 hit x 5: hold", BSV2.leave_hold(st, mk_info(4), mk_S(), BARM, NOW, X, "bsv2", "last_hit", nil) == true)
  local l = log_has("PAD_LEAVE_HOLD")
  if HAS_PRINT2 then
    check("PAD_LEAVE_HOLD logged", l and l:find("arm=4 hits_need=1", 1, true) and l:find("exit_gt=92", 1, true)
          and l:find("iv=42", 1, true) and l:find("site=bsv2 why=last_hit", 1, true), l)
  end
  BSV2.leave_hold(st, mk_info(4), mk_S(), BARM, NOW + 1, X, "bsv2", "last_hit", nil)
  if HAS_PRINT2 then
    check("logged on change only", log_count("PAD_LEAVE_HOLD") == 1, log_count("PAD_LEAVE_HOLD"))
  end
  check("armour 5 = 1 hit: go (the engine kills only on damage > armour)",
        BSV2.leave_hold(st, mk_info(5), mk_S(), BARM, NOW, X, "bsv2", "last_hit", nil) == false)
  l = log_has("PAD_LEAVE_GO")
  if HAS_PRINT2 then
    check("PAD_LEAVE_GO go=survive", l and l:find("go=survive", 1, true) and l:find("arm=5", 1, true), l)
  end
  LEFT, FRONT = 0, nil
  check("no front wall: go (staying gains nothing)",
        BSV2.leave_hold(st, mk_info(4), mk_S(), BARM, NOW, X, "bsv2", "rate", nil) == false)
  if HAS_PRINT2 then
    check("go=no_gain logged", (log_has("PAD_LEAVE_GO") or ""):find("go=no_gain", 1, true))
  end
  LEFT, FRONT = 1, PAD_Y * 256 + PILL_X
  check("base armour under BSV2_BASE_GIVE_MIN: go",
        BSV2.leave_hold(st, mk_info(4), mk_S(), C.BSV2_BASE_GIVE_MIN - 1, NOW, X, "bsv2", "last_hit", nil) == false)
  check("base armour unknown: hold",
        BSV2.leave_hold(st, mk_info(4), mk_S(), nil, NOW, X, "bsv2", "last_hit", nil) == true)
  -- 3 fires in the exit with no wall left to take one: 15 armour needed
  local S = mk_S(); S.v2.f1 = nil
  LEFT, FRONT = 1, PAD_Y * 256 + PILL_X
  check("armour 10, 2 hits (3 fires - 1 wall): go",
        BSV2.leave_hold(st, mk_info(10), S, BARM, NOW, X, "bsv2", "last_hit", nil) == false)
  check("armour 9, 2 hits: hold",
        BSV2.leave_hold(st, mk_info(9), S, BARM, NOW, X, "bsv2", "last_hit", nil) == true)
  C.PAD_LEAVE_SURVIVE_TURN = false
  LOG = {}
  check("knob off: go", BSV2.leave_hold(st, mk_info(4), mk_S(), BARM, NOW, X, "bsv2", "last_hit", nil) == false)
  check("knob off: no log", #LOG == 0, #LOG)
  C.PAD_LEAVE_SURVIVE_TURN = K0
end

print("4. angry-pill move (refuel_angry_move M.step)")
do
  local QB = { mx = 110, my = PAD_Y, owner = "friendly" }
  local find0 = RAM.find
  RAM.find = function() return { id = 7, b = QB, travel = 60, dist = 7.5 }, nil, "" end
  local function run(arm, knob)
    C.PAD_LEAVE_SURVIVE_TURN = knob
    local st = { tick = NOW }
    local S = mk_S()
    st._bss = S
    local info = mk_info(arm)
    info.base = nil   -- base armour unknown: the gain test passes on it
    local r = RAM.step(st, {}, info, S, NOW, X)
    local key = U.mkey(PAD_X, PAD_Y)
    return r, st, S, (st.blocked and st.blocked[key]) or nil
  end
  -- dest east: 67 turn + 40 drive = 107 gt: fires now+32, +74 = 2; the
  -- turn's (to now+67) 2 fires, the wall takes 1 (LEFT 1): 1 hit.
  LOG = {}
  local r, st, S, blk = run(4, true)
  check("armour 4: stays (step false)", r == false, r)
  check("armour 4: pad not blocked", blk == nil, blk)
  check("armour 4: no pin", st._refuel_angry == nil)
  check("armour 4: no goal drop mark", st._bsv2_leave == nil)
  local l = log_has("PAD_LEAVE_HOLD")
  if HAS_PRINT2 then
    check("PAD_LEAVE_HOLD site=angry_move dest=(110,131)",
          l and l:find("site=angry_move", 1, true) and l:find("dest=(110,131)", 1, true), l)
  end
  r, st, S, blk = run(5, true)
  check("armour 5: leaves (step true)", r == true, r)
  check("armour 5: pad blocked, pin set", blk ~= nil and st._refuel_angry and st._refuel_angry.id == 7)
  check("armour 5: goal drop mark (BSV2_LEAVE_DROP_GOAL)", st._bsv2_leave and st._bsv2_leave.why == "angry_move")
  if HAS_PRINT2 then
    check("PAD_LEAVE_GO go=survive", (log_has("PAD_LEAVE_GO") or ""):find("go=survive", 1, true))
  end
  r, st, S, blk = run(4, false)
  check("knob off, armour 4: leaves", r == true and blk ~= nil, r)
  C.PAD_LEAVE_SURVIVE_TURN = K0
  RAM.find = find0
end

print("5. builder.lua leave site")
do
  local f = io.open("builder.lua", "r")
  local src = f:read("*a"); f:close()
  local a = src:find('BSV2.leave_hold(state, info, S, barm, now, x2, "bsv2", why_leave, nil)', 1, true)
  local b = src:find("BSV2.leave(state, tmx, tmy, why_leave, now", 1, true)
  check("leave_hold asked before BSV2.leave", a and b and a < b, tostring(a) .. "/" .. tostring(b))
  check("enemy_tank exempt", src:find('why_leave ~= "enemy_tank"', 1, true) ~= nil)
  check("knob gate", src:find("why_leave and C.PAD_LEAVE_SURVIVE_TURN", 1, true) ~= nil)
end

check("no global print2 defined by this test", rawget(_G, "print2") == nil, rawget(_G, "print2"))
print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
