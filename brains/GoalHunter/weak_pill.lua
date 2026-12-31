-- WEAK PILL STRAIGHT (C.WEAK_PILL_STRAIGHT, 2026-12-30). John: bots "do not go
-- in a straight line to kill a mostly damaged pill and want to drive in a big
-- arc around it".
--
-- A pill we have just shot is angry, so the take used to be planned as a
-- covered one: the bot drove round to a covered spot, for seconds, with the
-- pill 1 or 2 shells from dead. Here the take of a pill with
-- 1..C.WEAK_PILL_MAX_HEALTH health, whatever its anger, goes straight in
-- (substate kill_hardline, goal._weak_run): the tank faces the pill as soon
-- as a shell can reach it and fires (steering.lua). Then, M.move:
--   * swerve: hold the distance, and turn away once the shells in the air
--     finish the pill;
--   * plow: 1 health and a slow pill: keep driving at it, so the pickup comes
--     sooner.
-- 108 arena runs (2026-12-30): the swerve saved 7 to 11 armour at every
-- health; the plow picked the pill up 2 to 3 s sooner, and cost no more
-- armour only at 1 health with a pill that shoots about once a second.
--
-- Only when it is a good trade (M.check):
--   * the tank is on land, within C.HARDLINE_ENGAGE_RANGE of the pill;
--   * the shell line from the place it will shoot from is clear;
--   * shells for every health point plus C.WEAK_PILL_SPARE_SHELLS;
--   * armour for the hits the pill gets in, at its fire speed, until it is dead
--     and its shells in the air have landed;
--   * no other enemy pill in range of the tank or of the place it shoots from;
--   * not a blitz-only take, a charge-now that fell back to the careful way,
--     or a suicide run.
-- Otherwise the old plan stands.
local C   = require("constants")
local bit = require("bitcompat")
local print2 = require("print2")

local M = {}

local HIT = 5   -- armour one pill shell takes
local LPX = {}  -- reused live_physics context

-- Engine ticks from now until the last shell lands: the drive into reach,
-- the turn, one reload per further shell, the flight.
function M.kill_ticks(dist, reach, health)
  local over = math.max(0, dist - reach)
  return over * (C.WEAK_PILL_TICKS_PER_TILE or 40) + (C.WEAK_PILL_TURN_TICKS or 40)
    + (health - 1) * 13 + math.min(dist, reach) * 8
end

-- Engine ticks between two shots of a pill at `anger` (0..1). pillbox.c: a
-- hit divides the reload by the divisor, floored at the minimum, and it climbs
-- one count per pill_cooldown_ticks. Reload counts run on the pill update, 50
-- a second = 2 engine ticks each. Anger is C.PILL_ANGER_BUMP a hit and fades
-- over C.PILL_ANGER_DECAY, so what it has faded tells how far the reload has
-- climbed since. The faster of two readings: the fewest hits that give this
-- anger, or a pill that was at full heat.
function M.interval(anger, x)
  local top, lo = x.pill_attack_ticks or 100, x.pill_attack_min_ticks or 6
  if anger <= 0 then return top * 2 end
  local bump, div = C.PILL_ANGER_BUMP or 0.3333, x.pill_angry_divisor or 2
  local climb = (C.PILL_ANGER_DECAY or 3000) / (x.pill_cooldown_ticks or 32)
  local k = math.ceil(anger / bump - 0.001)
  local few = math.max(lo, top / div ^ k) + math.max(0, k * bump - anger) * climb
  local hot = lo + (1 - math.min(1, anger)) * climb
  return math.max(lo, math.min(top, few, hot)) * 2
end

-- "plow" or "swerve" for a pill of this health and engine ticks per shot.
function M.move(health, iv)
  if health <= 1 and iv >= (C.WEAK_PILL_PLOW_MIN_INTERVAL or 100) then return "plow" end
  return "swerve"
end

-- Armour the pill takes from us in that time. iv = its engine ticks per shot.
function M.armour_cost(ticks, iv)
  return HIT * math.ceil(ticks / math.max(1, iv))
end

-- x: health, dist, reach (squares), shells, armour, interval, inboat,
-- line_clear (function), other_pill (function). Returns ok, why, cost.
function M.check(x)
  if x.health < 1 or x.health > (C.WEAK_PILL_MAX_HEALTH or 4) then return false, "health" end
  if x.inboat then return false, "boat" end
  if x.dist > (C.HARDLINE_ENGAGE_RANGE or 10) then return false, "dist" end
  if x.shells < x.health + (C.WEAK_PILL_SPARE_SHELLS or 1) then return false, "shells" end
  local cost = M.armour_cost(M.kill_ticks(x.dist, x.reach, x.health)
    + (M.move(x.health, x.interval) == "plow" and (C.WEAK_PILL_AFTER_PLOW_TICKS or 50)
       or (C.WEAK_PILL_AFTER_TICKS or 25)), x.interval)
  if x.armour <= cost then return false, "armour", cost end
  if x.other_pill() then return false, "other_pill", cost end
  if not x.line_clear() then return false, "line", cost end
  return true, "go", cost
end

-- The live check for a goal.
function M.goal_check(goal, world, info, pill, now)
  local px, py = pill.mx + 0.5, pill.my + 0.5
  local tx, ty = info.tankx / 256, info.tanky / 256
  local dx, dy = px - tx, py - ty
  local dist = math.sqrt(dx * dx + dy * dy)
  local KL = require("kill_lgm")
  local reach = KL.shell_travel(C.GUNSIGHT_MAX, KL.all_on()) / 256
  -- The place it shoots from: here, or where the straight line comes in reach.
  local f = dist > reach and (dist - reach) / dist or 0
  local sx, sy = tx + dx * f, ty + dy * f
  local iv = M.interval(
    require("pt2_attack").anger_now(pill, now), require("live_physics").context(info, LPX))
  local ok, why, cost = M.check({
    health = pill.health or 0, dist = dist, reach = reach, inboat = info.inboat,
    shells = info.shells or 0, armour = info.armour or 0, interval = iv,
    other_pill = function()
      local r = C.PILL_FIRE_RANGE or 8
      for id, p in pairs(world.pills or {}) do
        if id ~= goal.target_id and p.owner ~= "friendly" and not p.in_tank
           and (p.health or 0) > 0 and p.mx and p.my then
          local ax, ay = p.mx + 0.5, p.my + 0.5
          if (ax - tx) ^ 2 + (ay - ty) ^ 2 <= r * r
             or (ax - sx) ^ 2 + (ay - sy) ^ 2 <= r * r then return true end
        end
      end
      return false
    end,
    line_clear = function()
      return require("steering").shot_path_clear(info, world,
        math.floor(px * 256), math.floor(py * 256), pill.mx, pill.my, 0,
        math.floor(sx * 256), math.floor(sy * 256)) and true or false
    end,
  })
  return ok, why, cost, dist, iv
end

-- Substates the run may start from: nothing fired yet, builder not at work.
local FROM = { plan_position = true, approach = true, aim = true,
  in_range_position = true, in_range_aim_pre = true, in_range_aim = true,
  in_range_aim_finetune = true }

local function leave(goal)
  goal._weak_run, goal._weak_move = nil, nil
  goal._kill_rush, goal._kill_rush_decided = nil, nil
  goal._hardline_abort, goal._hardline_bad = nil, nil
  goal._hardline_mx, goal._hardline_my = nil, nil
end

-- One think. Returns "start" (caller returns), "run" (kill_hardline carries
-- on), "swerve" (caller turns away), "dead" (caller clears the goal), "replan" (caller plans again), or nil.
-- A run that ends early does not start again on the same goal.
function M.update(goal, state, world, info, now, blitz_only)
  local pill = goal.target_id and world.pills and world.pills[goal.target_id]
  if goal._weak_run then
    local why
    if not pill or (pill.health or 0) <= 0 or pill.in_tank
       or pill.owner == "friendly" then why = "pill_dead"
    elseif not C.WEAK_PILL_STRAIGHT then why = "knob_off"
    elseif pill.health > (C.WEAK_PILL_MAX_HEALTH or 4) then why = "armour_up"
    elseif (info.shells or 0) <= 0 then why = "shells"
    elseif goal._hardline_abort then why = "no_square"
    elseif now - goal._weak_run > (C.WEAK_PILL_MAX_TICKS or 250) then why = "time" end
    -- Our shells in the air finish the pill, so turn away.
    if not why and goal._weak_move == "swerve"
       and (goal._on_target_in_flight or 0) >= pill.health then
      print2(string.format("WEAK_PILL_SWERVE t=%d pill=#%s hp=%d in_air=%d after=%d armour=%d",
        now, tostring(goal.target_id), pill.health, goal._on_target_in_flight,
        now - goal._weak_run, info.armour or 0))
      leave(goal)
      goal._weak_done = true
      return "swerve"
    end
    if not why then return "run" end
    print2(string.format("WEAK_PILL_EXIT t=%d pill=#%s reason=%s after=%d armour=%d",
      now, tostring(goal.target_id), why, now - goal._weak_run, info.armour or 0))
    leave(goal)
    goal._weak_done = true
    return why == "pill_dead" and "dead" or "replan"
  end
  if not C.WEAK_PILL_STRAIGHT or goal._weak_done or goal._kill_rush
     or goal._ping_suicide or goal._charge_now or goal._charge_now_careful
     or goal._finish_run or blitz_only or not FROM[goal.substate or ""]
     or state.is_pill_suicider or state.ammo_deprived
     or not pill or pill.owner == "friendly" or pill.in_tank
     or (pill.health or 0) < 1
     or pill.health > (C.WEAK_PILL_MAX_HEALTH or 4) then return nil end
  local ok, why, cost, dist, iv = M.goal_check(goal, world, info, pill, now)
  if not ok then
    if goal._weak_no ~= why then
      goal._weak_no = why
      print2(string.format("WEAK_PILL_NO t=%d pill=#%s hp=%d why=%s dist=%.1f armour=%d cost=%s interval=%.0f sub=%s",
        now, tostring(goal.target_id), pill.health, why, dist, info.armour or 0,
        tostring(cost), iv, tostring(goal.substate)))
    end
    return nil
  end
  print2(string.format("WEAK_PILL_STRAIGHT t=%d pill=#%s hp=%d dist=%.1f armour=%d cost=%d interval=%.0f shells=%d move=%s sub=%s",
    now, tostring(goal.target_id), pill.health, dist, info.armour, cost, iv, info.shells, M.move(pill.health, iv),
    tostring(goal.substate)))
  leave(goal)
  goal._weak_run, goal._weak_move = now, M.move(pill.health, iv)
  goal._attack_start_tick = now   -- count our shells from here
  goal._kill_rush, goal._kill_rush_decided = true, true
  goal._aim_locked = nil
  goal.substate = "kill_hardline"
  goal.wall_shield, goal.wall_mx, goal.wall_my = false, nil, nil
  return "start"
end

return M
