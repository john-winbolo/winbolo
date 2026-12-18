-- =========================================================================
-- test_tank_aim_key_delay.lua -- standalone unit tests (2026-12-18) for
-- C.TANK_COMBAT_AIM_KEY_DELAY (steering.engage_launch_pose).
--
-- JM (live server, Dec 2026): two bots duelled nose to nose, each shooting
-- just left, then just right, of the other, over and over. The bots' keys
-- reached the engine late (a remote Bot Host does not predict its own tank).
-- The engage aim compared the snapshot's gun with the lead, so the turn keys
-- still on their way swung the gun past the target, and a shot fired as the
-- gun crossed landed on the far side. duel_sidemiss_off (delay 5): 48 % hits,
-- 61 % of the misses on the other side from the one before.
--
-- 1. engage_launch_pose: nil with the knob off and at D = 1; otherwise the
--    snapshot's gun plus the turn keys in flight, extra = D - 1.
-- 2. A closed loop: a fake engine (the lgm_aim engine facts: two tankTurn
--    calls a think, the 1/8 ramp on the first 6 held calls, keys landing
--    D - 1 thinks late) and the engage turn rule and 3-brad fire gate of
--    steering.lua, at a still target 5 squares away. Knob off: the gun
--    swings through the target and the shots land off it, on both sides
--    (D = 5; at D = 3 this still target is hit). Knob on, D = 1, 3, 5:
--    every shot leaves within the gate.
-- 3. The presets.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_tank_aim_key_delay.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
local bit = require("bitcompat")

_G.KEY_SHOOT, _G.KEY_FASTER, _G.KEY_SLOWER = 0x01, 0x10, 0x20
_G.KEY_TURNLEFT, _G.KEY_TURNRIGHT = 0x04, 0x08
_G.KEY_MORERANGE, _G.KEY_LESSRANGE = 0x40, 0x80
_G.TERRAIN_MASK = 0xFF
_G.get_terrain = function() return 7 end      -- grass everywhere

local C = require("constants")
local LA = require("lgm_aim")
local steer = require("steering")
local band, bor = bit.band, bit.bor

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print(string.format("  ok   %s   (%s)", name, tostring(got)))
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end
local function adiff(a, b) local d = (b - a) % 256; if d >= 128 then d = d - 256 end; return d end

local HELM = C.TANK_COMBAT_AIM_KEY_DELAY
-- D fixed (no online measure) so each case runs at a known delay.
C.LGM_AIM_DELAY_EST = false
C.LGM_AIM_KEYS_IN_FLIGHT = true
C.TEST_KEY_DELAY_THINKS = 0

local RATE = steer.turn_rate_brads({}, 7)     -- brads per think on grass

-- ── fake engine ──────────────────────────────────────────────────────────
local function new_engine(ang, D)
  return { x = 100 * 256 + 128, y = 100 * 256 + 128, ang = ang, D = D, q = {},
           fl = 0, fr = 0, shots = {} }
end
local function eng_turn(e, k)
  local half = RATE / 2
  if band(k, KEY_TURNLEFT) ~= 0 then
    local a = half
    if e.fl < 6 then e.fl = e.fl + 1; a = a / 8 end
    e.ang = (e.ang - a) % 256
  else e.fl = 0 end
  if band(k, KEY_TURNRIGHT) ~= 0 then
    local a = half
    if e.fr < 6 then e.fr = e.fr + 1; a = a / 8 end
    e.ang = (e.ang + a) % 256
  else e.fr = 0 end
end
-- keys tick (turn), then the game tick: fire first, then turn again.
local function eng_step(e, keys)
  eng_turn(e, keys)
  if band(keys, KEY_SHOOT) ~= 0 then e.shots[#e.shots + 1] = e.ang end
  eng_turn(e, keys)
end
local function eng_send(e, keys)
  e.q[#e.q + 1] = keys
  if #e.q >= e.D then eng_step(e, table.remove(e.q, 1)) end
end
local function snapshot(e)
  return { tankx = e.x, tanky = e.y, tank_angle = e.ang, direction = math.floor(e.ang),
           gunrange = 14, speed = 0, rules = { gunsight_max = 14 } }
end

print("1. engage_launch_pose")
do
  local function run_pose(knob, D, keys_in_flight)
    C.TANK_COMBAT_AIM_KEY_DELAY = knob
    C.LGM_AIM_DELAY_DEFAULT = D
    local state = { tick = 50 }
    local info = snapshot(new_engine(64, D))
    for t = 50 - 6, 49 do LA.note_sent(state, info, keys_in_flight, 0, t) end
    return steer.engage_launch_pose(state, info, 50)
  end
  check("knob off: nil", run_pose(false, 5, KEY_TURNRIGHT) == nil, "nil")
  check("D = 1 (a bot inside the server): nil", run_pose(true, 1, KEY_TURNRIGHT) == nil, "nil")
  local p = run_pose(true, 5, 0)
  check("D = 5, no turn in flight: the snapshot's gun", p and math.abs(p.ang - 64) < 1e-9, p and p.ang)
  check("D = 5: extra = 4 thinks", p and p.extra == 4, p and p.extra)
  p = run_pose(true, 5, KEY_TURNRIGHT)
  -- 4 thinks of right turn in flight: lgm_aim.pose adds up to 4 thinks of
  -- turn (less while its 1/8 ramp runs), and more than 2.
  local mv = p and adiff(64, p.ang)
  check("D = 5, right turns in flight: gun moves right 2..4 thinks of turn",
        mv and mv > 2 * RATE and mv <= 4 * RATE + 1e-9, mv and string.format("%.2f brads, RATE %.2f", mv, RATE))
  p = run_pose(true, 5, KEY_TURNLEFT)
  local mv2 = p and adiff(64, p.ang)
  check("D = 5, left turns in flight: the same the other way",
        mv2 and math.abs(mv2 + mv) < 1e-9, mv2 and string.format("%.2f", mv2))
end

-- ── 2. closed loop ───────────────────────────────────────────────────────
-- The engage turn rule (steering.lua tank_combat_steer) for a still target,
-- and its fire gate (|aim_corr| < TANK_COMBAT_AIM_GATE_BRADS), one shot per
-- 7 thinks at most (reload). Returns the shots' errors from the target.
local function duel_loop(knob, D, start_off)
  C.TANK_COMBAT_AIM_KEY_DELAY = knob
  C.LGM_AIM_DELAY_DEFAULT = D
  local tx, ty = 100 * 256 + 128 + 5 * 256, 100 * 256 + 128   -- 5 squares east
  local e = new_engine(64 + start_off, D)
  local state = { tick = 0 }
  local goal = {}
  local last_shot = -100
  for now = 1, 400 do
    state.tick = now
    local info = snapshot(e)
    local kd = steer.engage_launch_pose(state, info, now)
    local ox, oy = kd and kd.x or info.tankx, kd and kd.y or info.tanky
    local aim_dir = require("util").aim_at(ox, oy, tx, ty)
    local aim_corr = adiff(kd and kd.ang or info.tank_angle, aim_dir)
    local td = goal.td or 0
    if aim_corr > 2 then td = 1
    elseif aim_corr < -2 then td = -1
    else td = 0 end                               -- still target, on aim: stop
    goal.td = td
    local keys = 0
    if td == 1 then keys = KEY_TURNRIGHT elseif td == -1 then keys = KEY_TURNLEFT end
    if math.abs(aim_corr) < (C.TANK_COMBAT_AIM_GATE_BRADS or 3) and now - last_shot >= 7 then
      keys = bor(keys, KEY_SHOOT)
      last_shot = now
    end
    keys = LA.note_sent(state, info, keys, 0, now)
    eng_send(e, keys)
  end
  local bearing = require("util").aim_at_f(e.x, e.y, tx, ty)
  local errs = {}
  for i, a in ipairs(e.shots) do errs[i] = adiff(bearing, a) end
  return errs
end

local function summary(errs)
  local off, left, right, flips, last = 0, 0, 0, 0, nil
  for _, d in ipairs(errs) do
    if math.abs(d) >= 3 then
      off = off + 1
      local s = d > 0 and 1 or -1
      if s > 0 then right = right + 1 else left = left + 1 end
      if last and last ~= s then flips = flips + 1 end
      last = s
    end
  end
  return off, left, right, flips
end

print("\n2. closed loop, a still target 5 squares off, gun starts 40 brads off")
for _, D in ipairs({ 3, 5 }) do
  local errs = duel_loop(false, D, 40)
  local off, l, r, fl = summary(errs)
  print(string.format("   knob off, D=%d: %d shots, %d off by 3+ brads (L %d, R %d, side swaps %d)",
    D, #errs, off, l, r, fl))
  if D == 5 then
    check("knob off, D=5: shots miss on both sides (the bug)",
          off >= #errs / 2 and l > 0 and r > 0, string.format("%d/%d off", off, #errs))
  end
  errs = duel_loop(true, D, 40)
  off = summary(errs)
  local worst = 0
  for _, d in ipairs(errs) do if math.abs(d) > worst then worst = math.abs(d) end end
  print(string.format("   knob on,  D=%d: %d shots, %d off by 3+ brads, worst %.2f", D, #errs, off, worst))
  check(string.format("knob on, D=%d: every shot inside the 3-brad gate", D),
        #errs >= 10 and off == 0, string.format("%d shots, worst %.2f", #errs, worst))
end
do
  local errs = duel_loop(true, 1, 40)
  local off = summary(errs)
  check("knob on, D=1: unchanged, every shot inside the gate", #errs >= 10 and off == 0,
        string.format("%d shots", #errs))
end

print("\n3. presets")
check("HELM default is on", HELM == true, HELM)
check("KEEL preset turns it off", C.PRESETS.keel.TANK_COMBAT_AIM_KEY_DELAY == false,
      C.PRESETS.keel.TANK_COMBAT_AIM_KEY_DELAY)
check("MAST preset turns it off", C.PRESETS.mast.TANK_COMBAT_AIM_KEY_DELAY == false,
      C.PRESETS.mast.TANK_COMBAT_AIM_KEY_DELAY)

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
