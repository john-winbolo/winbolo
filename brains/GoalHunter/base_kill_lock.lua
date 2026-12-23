-- =========================================================================
-- base_kill_lock.lua -- drive over a base we just shot down
-- (C.BASE_KILL_FORCE_CAPTURE, Andrew, Dec 15 2026)
--
-- hvm15 g04 p0: attack_base shot base #7 (140,137) down to capturable with
-- 1 shell left. init.lua turned the goal into capture_base #7, but the next
-- timer replan picked refuel_at_base: the eval queue was built before the
-- kill and held no pool 3 row for #7, and the shell gate ("capture_base
-- needs 10 shells to start") threw out the only pool 3 row (another base).
-- The tank drove away and the base restocked. Andrew: "after shooting down
-- base 7, it almost always should be forced to drive over it before moving
-- on to another goal".
--
-- The lock starts when init.lua turns attack_base into capture_base (the
-- base reads capturable). While it holds, goals.pick_goal returns that
-- capture_base goal ahead of every pool. Only the higher overrides that
-- pick_goal checks first (suicide run, charge ping, pt2 finish lock, sea
-- harvest, command goal) come before it.
--
-- It ends (the normal goal choice decides again) when:
--   goal_changed   the live goal is not capture_base on this base any more
--                  (captured: init.lua invalidates it; restocked: init.lua
--                  turns it back into attack_base; or a higher override)
--   base_gone      the base is not in the world table
--   not_capturable the base is ours/allied, or hostile with health > 0
--   order          a player order is live (state._order)
-- and at once on these emergencies, existing values only:
--   armour         armour < IMMINENT_CAPTURE_MIN_ARMOUR (8). This is the
--                  floor the capture discount already uses; it also covers
--                  ARMOUR_CRITICAL (5), the critical flee line.
--   carry_shot     carrying pills and shot by a tank (the shot_by_tank
--                  urgent replan, state._shot_by_tank)
--   carry_panic    carrying pills and an enemy tank inside the panic range
--                  (OFF_BUILD_THREAT_RANGE, state._prev_panic_tank_in_range)
--   haul_flee      carrying pills and the haul flee hold is live
--                  (state._haul_flee_hold_until in the future)
-- No timeout (Andrew: no new numbers).
--
-- Gap (not covered): attack_base drops at 0 shells, and our last shell in
-- the air then kills the base. No attack_base to capture_base turn, so no
-- lock.
--
-- Its own module so goals.lua and Brain.think gain no new local or upvalue.
-- =========================================================================

local C = require("constants")

local M = {}

local function print2(s)
  if BRAIN_DEBUG_MODE then require("print2")(s) end
end

-- The same lookup init.lua's capture_base check uses (world.base_at).
local function base_at(world, mx, my)
  return require("world").base_at(world, mx, my)
end

-- init.lua, the attack_base -> capture_base turn.
function M.start(state, mx, my, now, info)
  if not C.BASE_KILL_FORCE_CAPTURE then return end
  state._base_kill_lock = { mx = mx, my = my, start = now }
  print2(string.format("BASE_KILL_LOCK_START t=%d base=(%d,%d) armour=%d shells=%d",
    now, mx, my, info and info.armour or -1, info and info.shells or -1))
end

-- The reason to end the lock now, or nil while it holds.
function M.end_reason(state, world, info, now)
  local L = state._base_kill_lock
  local g = state.goal
  if not g or g.kind ~= "capture_base" or g.mx ~= L.mx or g.my ~= L.my then
    return "goal_changed"
  end
  local b = base_at(world, L.mx, L.my)
  if not b then return "base_gone" end
  if b.owner ~= "hostile" and b.owner ~= "neutral" then return "not_capturable" end
  if b.owner == "hostile" and (b.health or 0) > 0 then return "not_capturable" end
  if state._order then return "order" end
  if (info.armour or 0) < (C.IMMINENT_CAPTURE_MIN_ARMOUR or 8) then
    return string.format("armour %d<%d", info.armour or 0, C.IMMINENT_CAPTURE_MIN_ARMOUR or 8)
  end
  if (info.carried_pills or 0) >= 1 then
    if state._shot_by_tank then return "carry_shot" end
    if state._prev_panic_tank_in_range then return "carry_panic" end
    local hu = state._haul_flee_hold_until
    if hu and hu > now then return "haul_flee" end
  end
  return nil
end

-- goals.pick_goal: true while the lock holds on the live goal.
function M.holds(state, world, info, quiet)
  local L = state._base_kill_lock
  if not L then return false end
  local now = state.tick or 0
  if not C.BASE_KILL_FORCE_CAPTURE then
    state._base_kill_lock = nil
    return false
  end
  local why = M.end_reason(state, world, info, now)
  if why then
    state._base_kill_lock = nil
    print2(string.format("BASE_KILL_LOCK_END t=%d base=(%d,%d) why=%s held=%dt",
      now, L.mx, L.my, why, now - L.start))
    return false
  end
  if not quiet then
    print2(string.format("BASE_KILL_LOCK_HOLD t=%d capture_base (%d,%d) armour=%d shells=%d",
      now, L.mx, L.my, info.armour or 0, info.shells or 0))
  end
  return true
end

return M
