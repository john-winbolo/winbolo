-- =========================================================================
-- test_haul_stuck_under_fire.lua -- standalone unit tests (2026-12-05) for
-- C.HAUL_STUCK_UNDER_FIRE, C.KILL_LGM_STUCK and C.KILL_LGM_LOS_BASES
-- (haul_avoid.lua M.tick / M.stuck_fire / M.kill_lgm_check, goals.lua
-- haul_flee_eval, kill_lgm.lua line_base_blocked / target_blocked).
-- Debug session 20261205_213607_4_shakedown_bcb bot1 t=85498..85640: kill_lgm
-- with 2 pills aboard, halted behind a hostile base, never fired, shot dead.
--   1. knobs: on by default, off in KEEL and MAST; the values.
--   2. haul: carry 2 + damage + still + no shell = fires (level 1.0, triggered).
--   3. haul: does not fire with carry 0, while moving, with no damage, or
--      after a shell went out.
--   4. haul knob off: the old level 0.5 ladder.
--   5. haul + kill_lgm goal: kill_lgm dropped, builder blocked, replan forced.
--   6. kill_lgm stuck, no damage: drops at KILL_LGM_STUCK_TICKS, not before.
--   7. kill_lgm stuck, damage: drops at STUCK_UNDER_FIRE_TICKS (carry 0).
--   8. kill_lgm progress: tank moving / shell fired / builder closer reset it;
--      builder walking away does not.
--   9. kill_lgm knob off: never drops.
--  10. block expiry.
--  11. KILL_LGM_LOS_BASES: hostile base between blocks, friendly base and a
--      base under the builder do not.
-- No engine: a hand-made grass map.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_haul_stuck_under_fire.lua
-- =========================================================================

local SRC
for _, a in ipairs(arg or {}) do
  local v = a:match("^src=(.+)$")
  if v then SRC = v end
end
package.path = (SRC and (SRC .. "/?.lua;") or "") .. "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

if math.atan2 then
  local _a1, _a2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _a1(y) else return _a2(y, x) end end
end
local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end },
  { __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })
_G.print2 = _G.print2 or function() end
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 1
_G.OBJECT_NEUTRAL = _G.OBJECT_NEUTRAL or 4

local C      = require("constants")
local U      = require("util")
local threat = require("threat")
local G      = require("goals")
local HA     = require("haul_avoid")
local KL     = require("kill_lgm")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

U.ttype = function() return C.T_GRASS end
U.ttype_peek = U.ttype
threat.pill_at = function() return 0 end

local TX, TY = 136 * 256 + 128, 122 * 256 + 128

-- ── 1. knobs ─────────────────────────────────────────────────────────────
print("1. knobs")
do
  local D = dofile((SRC and (SRC .. "/") or "") .. "constants.lua")
  for _, k in ipairs({ "KILL_LGM_STUCK", "HAUL_STUCK_UNDER_FIRE", "KILL_LGM_LOS_BASES" }) do
    check(k .. " default true", D[k] == true, D[k])
    check(k .. " keel false", D.PRESETS.keel[k] == false, D.PRESETS.keel[k])
    check(k .. " mast false", D.PRESETS.mast[k] == false, D.PRESETS.mast[k])
  end
  check("KILL_LGM_STUCK_TICKS 100", D.KILL_LGM_STUCK_TICKS == 100, D.KILL_LGM_STUCK_TICKS)
  check("STUCK_UNDER_FIRE_TICKS 40", D.STUCK_UNDER_FIRE_TICKS == 40, D.STUCK_UNDER_FIRE_TICKS)
  check("KILL_LGM_STUCK_BLOCK_TICKS 300", D.KILL_LGM_STUCK_BLOCK_TICKS == 300,
        D.KILL_LGM_STUCK_BLOCK_TICKS)
end
C.KILL_LGM_STUCK, C.HAUL_STUCK_UNDER_FIRE, C.KILL_LGM_LOS_BASES = true, true, true
local W  = C.STUCK_UNDER_FIRE_TICKS
local WK = C.KILL_LGM_STUCK_TICKS
local BLK = C.KILL_LGM_STUCK_BLOCK_TICKS

-- A fresh bot: builder in tank, `carry` pills, 23 shells, standing still.
local function bot(carry, goal)
  local state = { tick = 1000, goal = goal or { kind = "none" }, perc = { enemy_lgms = {} },
                  pool_cache = {} }
  local info = { tankx = TX, tanky = TY, direction = 135, speed = 20, armour = 20,
                 shells = 23, carried_pills = carry, man_status = C.LGM_INTANK, objects = {} }
  return state, info
end

-- Run M.tick from state.tick for n thinks. step(t, state, info) may change
-- info before each think. Returns the first tick M.tick dropped kill_lgm, or nil.
local function run(state, info, n, step)
  local dropped
  for _ = 1, n do
    local t = state.tick
    if step then step(t, state, info) end
    if HA.tick(state, info, t) and not dropped then dropped = t end
    state.tick = t + 1
  end
  return dropped
end

-- ── 2. haul fires ────────────────────────────────────────────────────────
print("2. haul: carry 2 + damage + still + no shell")
do
  local state, info = bot(2)
  run(state, info, W + 1, function(t, s)
    if t == 1005 then s._last_damage_tick = t end
  end)
  local now = state.tick
  check("stuck_fire true", HA.stuck_fire(state, info, now) == true)
  local h = G.haul_flee_eval(state, info, 136, 122, { pills = {} })
  check("haul level 1.0", h.level == 1.0, h.level)
  check("haul triggered", h.triggered == true, h.triggered)
  check("h.stuck_fire", h.stuck_fire == true, h.stuck_fire)
  check("replan forced", state._force_replan_reason == "haul_stuck_fire", state._force_replan_reason)
  local seen = false
  for _, l in ipairs(LOG) do if l:find("^HAUL_STUCK_FIRE t=") and l:find("carry=2") then seen = true end end
  if HAS_PRINT2 then
    check("HAUL_STUCK_FIRE logged", seen)
  end
end

-- ── 3. haul does not fire ────────────────────────────────────────────────
print("3. haul: carry 0 / moving / no damage / shell fired")
do
  local state, info = bot(0)
  run(state, info, W + 1, function(t, s) if t == 1005 then s._last_damage_tick = t end end)
  check("carry 0: no", HA.stuck_fire(state, info, state.tick) == false)

  state, info = bot(2)
  run(state, info, W + 1, function(t, s, i)
    if t == 1005 then s._last_damage_tick = t end
    i.tankx = i.tankx + 16      -- full speed east
  end)
  check("moving: no", HA.stuck_fire(state, info, state.tick) == false)

  state, info = bot(2)
  run(state, info, W + 1)
  check("no damage: no", HA.stuck_fire(state, info, state.tick) == false)

  state, info = bot(2)
  run(state, info, W + 1, function(t, s, i)
    if t == 1005 then s._last_damage_tick = t end
    if t == 1020 then i.shells = 22 end
  end)
  check("shell fired 21 ticks ago: no", HA.stuck_fire(state, info, state.tick) == false)

  state, info = bot(2)
  run(state, info, W + 10, function(t, s) if t == 1000 then s._last_damage_tick = t end end)
  check("damage older than the window: no", HA.stuck_fire(state, info, state.tick) == false)
end

-- ── 4. haul knob off ─────────────────────────────────────────────────────
print("4. haul knob off")
do
  C.HAUL_STUCK_UNDER_FIRE = false
  local state, info = bot(2)
  run(state, info, W + 1, function(t, s) if t == 1005 then s._last_damage_tick = t end end)
  check("stuck_fire false", HA.stuck_fire(state, info, state.tick) == false)
  local h = G.haul_flee_eval(state, info, 136, 122, { pills = {} })
  check("old ladder: level 0.5", h.level == 0.5, h.level)
  check("not triggered", not h.triggered, h.triggered)
  check("no replan forced", state._force_replan_reason == nil, state._force_replan_reason)
  C.HAUL_STUCK_UNDER_FIRE = true
end

-- ── 5. haul + kill_lgm ───────────────────────────────────────────────────
local function lgm_at(mx, my, id)
  return { idnum = id or 3, mx = mx, my = my, wx = mx * 256 + 128, wy = my * 256 + 128 }
end
local function kgoal() return { kind = "kill_lgm", mx = 136, my = 125, target_id = 3 } end

print("5. haul + kill_lgm goal")
do
  C.KILL_LGM_STUCK = false   -- only the haul path here
  local state, info = bot(2, kgoal())
  state.perc.enemy_lgms = { lgm_at(136, 125) }
  state.pool_cache[13] = { goal = kgoal(), cost = 20 }
  local d = run(state, info, W + 1, function(t, s) if t == 1005 then s._last_damage_tick = t end end)
  check("KILL_LGM_STUCK off: kill_lgm_check itself never dropped", d == nil, d)
  check("builder 3 blocked", KL.target_blocked(state, 3, state.tick) == true)
  check("pool 13 cleared", state.pool_cache[13] == nil)
  check("replan forced", state._force_replan_reason == "haul_stuck_fire", state._force_replan_reason)
  C.KILL_LGM_STUCK = true
end

-- ── 6. kill_lgm stuck, no damage ─────────────────────────────────────────
print("6. kill_lgm stuck, no damage, carry 0")
do
  local state, info = bot(0, kgoal())
  state.perc.enemy_lgms = { lgm_at(136, 125) }
  state.pool_cache[13] = { goal = kgoal(), cost = 20 }
  local d = run(state, info, WK - 1)
  check("not before KILL_LGM_STUCK_TICKS", d == nil, d)
  d = run(state, info, 2)
  check("drops at 1000 + KILL_LGM_STUCK_TICKS", d == 1000 + WK, d)
  check("builder 3 blocked", KL.target_blocked(state, 3, state.tick) == true)
  check("pool 13 cleared", state.pool_cache[13] == nil)
  check("replan forced", state._force_replan_reason == "kill_lgm_stuck", state._force_replan_reason)
  local seen = false
  for _, l in ipairs(LOG) do
    if l:find("^KILL_LGM_STUCK t=" .. (1000 + WK)) and l:find("still_ticks=") and l:find("last_fire_age=")
       and l:find("dmg_age=") and l:find("target=3") then seen = true end
  end
  if HAS_PRINT2 then
    check("KILL_LGM_STUCK logged", seen)
  end
end

-- ── 7. kill_lgm stuck, under fire ────────────────────────────────────────
print("7. kill_lgm stuck, damage, carry 0")
do
  local state, info = bot(0, kgoal())
  state.perc.enemy_lgms = { lgm_at(136, 125) }
  local d = run(state, info, WK, function(t, s) if t == 1010 then s._last_damage_tick = t end end)
  check("drops at 1000 + STUCK_UNDER_FIRE_TICKS", d == 1000 + W, d)
end

-- ── 8. kill_lgm progress ─────────────────────────────────────────────────
print("8. kill_lgm progress")
do
  local state, info = bot(0, kgoal())
  state.perc.enemy_lgms = { lgm_at(136, 125) }
  local d = run(state, info, WK + 50, function(t, s, i)
    if t % 60 == 0 then i.tankx = i.tankx + 40 end
  end)
  check("tank moving every 60 ticks: no drop", d == nil, d)

  state, info = bot(0, kgoal())
  state.perc.enemy_lgms = { lgm_at(136, 125) }
  d = run(state, info, WK + 50, function(t, s, i)
    if t % 60 == 0 then i.shells = i.shells - 1 end
  end)
  check("a shell every 60 ticks: no drop", d == nil, d)

  state, info = bot(0, kgoal())
  local man = lgm_at(136, 130)
  state.perc.enemy_lgms = { man }
  d = run(state, info, WK + 50, function(t)
    if t % 60 == 0 then man.wy = man.wy - 40 end
  end)
  check("builder closer every 60 ticks: no drop", d == nil, d)

  state, info = bot(0, kgoal())
  man = lgm_at(136, 125)
  state.perc.enemy_lgms = { man }
  d = run(state, info, WK + 5, function(t)
    if t % 10 == 0 then man.wy = man.wy + 40 end
  end)
  check("builder walking away: drops", d == 1000 + WK, d)

  state, info = bot(0, { kind = "attack_base", mx = 1, my = 1 })
  d = run(state, info, WK + 5)
  check("other goal: no drop", d == nil and state._kill_lgm_bl == nil, d)
end

-- ── 9. kill_lgm knob off ─────────────────────────────────────────────────
print("9. kill_lgm knob off")
do
  C.KILL_LGM_STUCK = false
  local state, info = bot(0, kgoal())
  state.perc.enemy_lgms = { lgm_at(136, 125) }
  local d = run(state, info, WK * 3, function(t, s) if t == 1010 then s._last_damage_tick = t end end)
  check("never drops", d == nil and state._kill_lgm_bl == nil, d)
  check("no replan forced", state._force_replan_reason == nil, state._force_replan_reason)
  C.KILL_LGM_STUCK = true
end

-- ── 10. block expiry ─────────────────────────────────────────────────────
print("10. block expiry")
do
  local state = { _kill_lgm_bl = { [3] = 2000 } }
  check("blocked at 1999", KL.target_blocked(state, 3, 1999) == true)
  check("free at 2000", KL.target_blocked(state, 3, 2000) == false)
  check("entry removed", state._kill_lgm_bl[3] == nil)
  check("other builder free", KL.target_blocked(state, 4, 1500) == false)
  check("block length", BLK == 300, BLK)
end

-- ── 11. LOS bases ────────────────────────────────────────────────────────
print("11. KILL_LGM_LOS_BASES")
do
  local function world_with(owner, mx, my)
    return { base_at = { [my * 256 + mx] = { base = { owner = owner, health = 90 } } } }
  end
  check("hostile base between: blocked",
        KL.line_base_blocked(world_with("hostile", 136, 123), 136, 122, 136, 125) == true)
  check("friendly base between: clear",
        KL.line_base_blocked(world_with("friendly", 136, 123), 136, 122, 136, 125) == false)
  check("hostile base under the builder: clear",
        KL.line_base_blocked(world_with("hostile", 136, 125), 136, 122, 136, 125) == false)
  check("hostile base under the tank: clear",
        KL.line_base_blocked(world_with("hostile", 136, 122), 136, 122, 136, 125) == false)
  check("no bases: clear", KL.line_base_blocked({}, 136, 122, 136, 125) == false)
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
