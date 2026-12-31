local bit = require('bitcompat')
-- =========================================================================
-- GoalHunter/attack.lua — pill attack position planning + substate machines
-- =========================================================================

local C      = require("constants")
local TAG    = "[" .. C.BRAIN_NAME .. "]"
local U      = require("util")
local PF     = require("pathfinder")
local cpf    = require("cpathfinder")
local log    = require("logger")
local threat = require("threat")
local danger = require("danger")
local shot_tracker = require("shot_tracker")
local QR = require("quick_repair")   -- C.QUICK_REPAIR_ON_TAKE: shell landing ticks
local shield = require("attack_shield")
local viz    = require("viz")
local squad      = require("squad")
local ally_state = require("ally_state")
local SM         = require("spot_margin")  -- blitz spot LOS margin (2026-09-24)
local ST         = require("standoff_terrain")  -- C.STANDOFF_NO_WATER (2026-12-05)
local SW         = require("setup_water")       -- C.SETUP_NO_WATER (2026-12-16)

local smart_cost = cpf.smart_cost
local KIND_PILL   = cpf.KIND_PILL
local KIND_NORMAL = cpf.KIND_NORMAL

local print2 = require("print2")
local opt    = require("optimize")
local KL     = require("kill_lgm")   -- shell model (C.SHELL_MODEL_RULES_ALL)
local SL     = require("shot_lane")  -- C.SHOT_CHECK_SPAWN_SQUARE (2026-12-16)
-- clock_us is registered as a C global. Cache the upvalue and provide
-- a no-op fallback so unit-test runs without the C host don't crash.
local clock_us = clock_us or function() return 0 end
print("[attack] loaded from: " .. tostring(debug.getinfo(1, "S").source))

local M = {}

local PRE_ENGAGE_SUBS = {
  plan_position=true, approach=true, gather_trees=true, build_walls=true,
  aim=true, in_range_position=true, in_range_aim_pre=true,
  in_range_aim=true, in_range_aim_finetune=true, detree=true,
  blitz_wait=true,
}

-- Substates where a blitz COMMANDER is still converging on its standoff but is
-- NOT yet parked in blitz_wait. The substate-independent early-GO uses this so a
-- slow commander rushes in when enough SOLDIERS are already parked waiting on it.
-- Excludes plan_position (standoff not finalized) and blitz_wait (its own handler).
local BLITZ_EARLY_GO_ENROUTE_SUBS = {
  gather_trees=true, approach=true, build_walls=true, detree=true,
  aim=true, in_range_position=true, in_range_aim_pre=true,
  in_range_aim=true, in_range_aim_finetune=true,
}

-- "Effectively stopped" gate for the substate transitions in approach
-- and in_range_position. Returns true if EITHER the reported speed is
-- at/below speed_tol OR the tank's wu position hasn't changed for the
-- last `still_ticks` ticks. Catches the corner case where info.speed
-- reads a low value (e.g. 4) but the tank is no longer making any
-- actual progress (terrain friction, wedged against a tile boundary,
-- etc.). Per-key trackers live on `state.attack_motion` so they
-- survive the per-tick goal-table swap without polluting the goal.
-- Pick which side to swerve toward based on perpendicular cover.
-- Samples 2 tiles perpendicular to the tank->pill line, walks each
-- back to the pill counting cover (forest/walls/friendly pills) and
-- subtracting hazards (water/swamp/rubble/enemy bases). The side with
-- more cover wins. Sets goal._best_swerve_dir (1=LEFT-sample,
-- -1=RIGHT-sample) and goal._swerve_viz for the HUD overlay.
-- Called from BOTH the legacy aim->swerve path AND PPT shoot_pill->
-- swerve so PPT doesn't fall back to a random direction.
-- swerve_side_scores: the two sides' scores, with the hazards apart from
-- the cover (C.SWERVE_AVOID_REPAIR_SIDE reads a side as terrain-blocked when
-- it has a hazard: a -10 out-of-range tile on its sample line, or the deep-
-- water retreat penalty). The sums are exactly the old scores. nil when the
-- tank sits on the pill. quick_repair.side_scores is this function.
local function swerve_side_scores(world, pmx, pmy, tmx, tmy, is_ppt)
  local dx = pmx - tmx
  local dy = pmy - tmy
  local len = math.sqrt(dx * dx + dy * dy)
  if len <= 0.01 then return nil end
  local ux, uy = dx / len, dy / len
  local tcx, tcy = tmx + 0.5, tmy + 0.5
  local pcx, pcy = pmx + 0.5, pmy + 0.5
  local lfx = tcx + (-uy) * 2
  local lfy = tcy + ux * 2
  local rfx = tcx + uy * 2
  local rfy = tcy + (-ux) * 2
  -- Push the far end of each cover line SWERVE_COVER_EXTEND_TILES further
  -- out along the pill->sample direction. The pill end is the origin and
  -- stays put; only the outer end grows, so the walk also scores the tile
  -- just beyond the sample point (cover or hazard sitting right where the
  -- swerve arc ends). Viz uses the extended points so the overlay is the
  -- line actually walked.
  do
    local ext = C.SWERVE_COVER_EXTEND_TILES or 0.5
    local function extend(fx, fy)
      local ex, ey = fx - pcx, fy - pcy
      local l = math.sqrt(ex * ex + ey * ey)
      if l <= 0.01 then return fx, fy end
      return fx + ex / l * ext, fy + ey / l * ext
    end
    lfx, lfy = extend(lfx, lfy)
    rfx, rfy = extend(rfx, rfy)
  end

  local fire_r2 = C.PILL_FIRE_RANGE * C.PILL_FIRE_RANGE
  local function in_fire_range(bx, by)
    local ddx = bx - pmx
    local ddy = by - pmy
    return ddx * ddx + ddy * ddy <= fire_r2
  end
  local function count_cover(fx0, fy0)
    local n = 0
    local hz = 0
    U.line_walk(fx0, fy0, pcx, pcy, function(bx, by)
      if not U.in_map(bx, by) then return end
      local tt = U.ttype(bx, by)
      -- pill_at[k] is a list of {id=,pill=} records (see world.lua:32) —
      -- old code did world.pills[<list>] which is always nil, so the
      -- friendly_pill cover bonus never fired.
      local plist = world.pill_at[by * 256 + bx]
      local friendly_pill = false
      if plist then
        for _, e in ipairs(plist) do
          if e.pill and e.pill.owner == "friendly" then
            friendly_pill = true; break
          end
        end
      end
      local base_entry = world.base_at[by * 256 + bx]
      local enemy_base = base_entry and base_entry.base
                         and base_entry.base.owner == "hostile"
      if in_fire_range(bx, by) then
        if tt == C.T_FOREST or tt == C.T_BUILDING or tt == C.T_HALFBUILD then
          n = n + 1
        end
        if friendly_pill then n = n + 3 end
        if enemy_base then n = n - 10 end
      else
        if tt == C.T_BUILDING or tt == C.T_HALFBUILD
           or tt == C.T_RIVER  or tt == C.T_DEEPSEA
           or tt == C.T_SWAMP  or tt == C.T_RUBBLE then
          n = n - 10; hz = hz + 1
        end
        if friendly_pill then n = n - 10; hz = hz + 1 end
        if enemy_base then n = n - 10; hz = hz + 1 end
      end
    end)
    return n, hz
  end

  local left_cover,  left_hz  = count_cover(lfx, lfy)
  local right_cover, right_hz = count_cover(rfx, rfy)

  -- Deep-water penalty on the swerve retreat path. The tank swerves
  -- perpendicular then retreats outward from standoff to the setup
  -- circle. Check each side's retreat line (from standoff radius to
  -- approach radius along the swerve direction) for deep water.
  local standoff_r = is_ppt and C.PPT_STANDOFF or C.ATTACK_PILL_STANDOFF
  local setup_r    = standoff_r + C.ATTACK_APPROACH_OFFSET
  local DEEP_WATER_PENALTY = -50
  local function check_retreat_deepsea(perp_x, perp_y)
    local penalty = 0
    -- Walk from standoff radius to setup radius along the swerve
    -- direction (perpendicular + outward from pill).
    -- Sample every 0.5 tiles along the retreat line.
    local steps = math.ceil((setup_r - standoff_r) / 0.5)
    for i = 0, steps do
      local t = standoff_r + (setup_r - standoff_r) * i / steps
      -- retreat point: pill center + swerve-perpendicular offset + outward
      local rx = pcx + perp_x * 2 + ux * t
      local ry = pcy + perp_y * 2 + uy * t
      local rmx = math.floor(rx)
      local rmy = math.floor(ry)
      if U.in_map(rmx, rmy) and U.ttype(rmx, rmy) == C.T_DEEPSEA then
        penalty = penalty + DEEP_WATER_PENALTY
      end
    end
    return penalty
  end

  -- C.SWERVE_DEEP_WATER_SIDE: the check above samples past the pill (ux
  -- points from the tank to the pill), so it never sees the water beside
  -- the tank. This one walks the tank's own swerve path instead: tank ->
  -- side point -> retreat point (quick_repair.swerve_verts, the same points
  -- the repair-side fan uses), every half tile. Each sample with deep sea
  -- within SWERVE_SAMPLE_PERP_TILES (the swerve's own 2-tile side step)
  -- costs DEEP_WATER_PENALTY.
  local function path_deepsea(dir)
    local verts = QR.swerve_verts(tcx, tcy, pcx, pcy, dir)
    local R = QR.SWERVE_SAMPLE_PERP_TILES
    local R2 = R * R
    local deep = {}
    local function is_deep(bx, by)
      local k = by * 256 + bx
      local v = deep[k]
      if v == nil then
        v = U.in_map(bx, by) and U.ttype(bx, by) == C.T_DEEPSEA
        deep[k] = v
      end
      return v
    end
    local function near_deep(px, py)
      for by = math.floor(py - R), math.floor(py + R) do
        for bx = math.floor(px - R), math.floor(px + R) do
          -- distance from the point to the nearest point of tile (bx, by)
          local cx = px < bx and bx or (px > bx + 1 and bx + 1 or px)
          local cy = py < by and by or (py > by + 1 and by + 1 or py)
          local ddx, ddy = px - cx, py - cy
          if ddx * ddx + ddy * ddy <= R2 and is_deep(bx, by) then return true end
        end
      end
      return false
    end
    local penalty = 0
    local ax, ay = tcx, tcy
    for vi = 1, #verts do
      local bx, by = verts[vi].x, verts[vi].y
      local sl = math.sqrt((bx - ax) * (bx - ax) + (by - ay) * (by - ay))
      local n = math.max(1, math.ceil(sl * 2))
      for i = (vi == 1) and 0 or 1, n do
        if near_deep(ax + (bx - ax) * i / n, ay + (by - ay) * i / n) then
          penalty = penalty + DEEP_WATER_PENALTY
        end
      end
      ax, ay = bx, by
    end
    return penalty
  end

  local left_deep, right_deep
  if C.SWERVE_DEEP_WATER_SIDE then
    left_deep  = path_deepsea(1)
    right_deep = path_deepsea(-1)
  else
    left_deep  = check_retreat_deepsea(-uy, ux)
    right_deep = check_retreat_deepsea(uy, -ux)
  end
  local left_base, right_base = left_cover, right_cover
  left_cover  = left_cover  + left_deep
  right_cover = right_cover + right_deep

  return {
    lfx = lfx, lfy = lfy, left_cover = left_cover,
    rfx = rfx, rfy = rfy, right_cover = right_cover,
    left_hazard  = left_hz > 0 or left_deep < 0,
    right_hazard = right_hz > 0 or right_deep < 0,
    left_base = left_base, right_base = right_base,
    left_deep = left_deep, right_deep = right_deep,
    pcx = pcx, pcy = pcy,
  }
end
QR.side_scores = swerve_side_scores

local function compute_best_swerve_dir(goal, world, pmx, pmy, tmx, tmy)
  local sc = swerve_side_scores(world, pmx, pmy, tmx, tmy, goal._is_ppt)
  if not sc then return end
  goal._best_swerve_dir = sc.left_cover >= sc.right_cover and 1 or -1
  goal._swerve_viz = {
    lfx = sc.lfx, lfy = sc.lfy, left_cover = sc.left_cover,
    rfx = sc.rfx, rfy = sc.rfy, right_cover = sc.right_cover,
    chosen = goal._best_swerve_dir,
    pcx = sc.pcx, pcy = sc.pcy,
    left_base = sc.left_base, right_base = sc.right_base,
    left_deep = sc.left_deep, right_deep = sc.right_deep,
    tmx = tmx, tmy = tmy,
  }
end

-- Enter swerve substate. Centralises the duplicated swerve-entry
-- setup (timing, direction, pill-dead flag) so all 6 entry points
-- (charge-kill, charge-defensive, engage-kill, engage-dodge,
-- shoot_pill, lgm-near) share one path.
--
-- A pill_suicider NEVER gets here: every call site is gated on
-- `not state.is_pill_suicider` (defensive swerves are cancelled, the
-- pill-dead "kill" swerves run suicider_kill_handoff instead). This is
-- the single choke point that sets substate="swerve", so the
-- BRAIN_DEBUG_MODE SWERVE_ENTER line below is the proof of that rule:
-- a suicider must emit zero SWERVE_ENTER lines over a whole game.
--
-- mode:
--   "kill"      — pill dead or enough shots fired (offensive swerve)
--   "defensive" — pill still alive, dodging return fire
local LOW_HP_SWERVE = { [1] = 30, [2] = 36, [3] = 40 }
local function enter_swerve(goal, world, state, info, pmx, pmy, mode)
  local now = state.tick or 0
  if BRAIN_DEBUG_MODE then
    print2(string.format("SWERVE_ENTER t=%d mode=%s sub=%s tid=%s pill=(%d,%d) suicider=%s",
      now, tostring(mode), tostring(goal.substate), tostring(goal.target_id),
      pmx, pmy, tostring(state.is_pill_suicider)))
  end
  local tmx = bit.rshift(info.tankx, 8)
  local tmy = bit.rshift(info.tanky, 8)
  goal.substate    = "swerve"
  goal._swerve_start = now
  if mode == "kill" then
    local low_hp_ticks = LOW_HP_SWERVE[goal._charge_start_hp]
    if low_hp_ticks then
      goal._swerve_ticks_left      = low_hp_ticks
      goal._swerve_turn_ticks_left = math.min(low_hp_ticks, C.SWERVE_TURN_TICKS)
    elseif goal._kill_attempt then
      goal._swerve_ticks_left      = C.SWERVE_TOTAL_TICKS
      goal._swerve_turn_ticks_left = C.SWERVE_TURN_TICKS
    else
      goal._swerve_ticks_left      = C.SWERVE_DEFENSIVE_TOTAL_TICKS
      goal._swerve_turn_ticks_left = C.SWERVE_DEFENSIVE_TURN_TICKS
    end
    goal._swerve_pill_dead = true
  else
    goal._swerve_ticks_left      = C.SWERVE_DEFENSIVE_TOTAL_TICKS
    goal._swerve_turn_ticks_left = C.SWERVE_DEFENSIVE_TURN_TICKS
    goal._swerve_pill_dead       = false
  end
  -- PT2_FINISH_SWERVE_TURN_TICKS (Andrew, Nov 17): a swerve on pill take
  -- v2's finish path (1-health pill, still angry, no cover) starts with
  -- this many turn ticks, whatever the mode. 0 = old rule.
  local _fin_turn = C.PT2_FINISH_SWERVE_TURN_TICKS or 0
  if _fin_turn > 0 and goal._pt2 and goal._pt2.finish then
    goal._swerve_turn_ticks_left = _fin_turn
    if (goal._swerve_ticks_left or 0) < _fin_turn then
      goal._swerve_ticks_left = _fin_turn
    end
    if BRAIN_DEBUG_MODE then
      print2(string.format("PT2_FINISH_SWERVE t=%d mode=%s turn=%d total=%d",
        now, tostring(mode), goal._swerve_turn_ticks_left, goal._swerve_ticks_left))
    end
  end
  -- C.SWERVE_DEEP_WATER_SIDE: score the sides again from where the tank is
  -- now. The aim-lock pick (attack aim substate) was made from another
  -- square, and its water may not be the water beside the tank here.
  if C.SWERVE_DEEP_WATER_SIDE or not goal._best_swerve_dir then
    compute_best_swerve_dir(goal, world, pmx, pmy, tmx, tmy)
  end
  goal._swerve_dir = goal._best_swerve_dir or ((now % 2 == 0) and 1 or -1)
  if BRAIN_DEBUG_MODE then
    local sv = goal._swerve_viz
    if sv then
      print2(string.format(
        "SWERVE_SIDE_SCORES t=%d tank=(%d,%d) pill=(%d,%d) L=%d (cover %d deep %d) R=%d (cover %d deep %d)"
        .. " pick=%s from=(%d,%d) deep_rule=%s",
        now, tmx, tmy, pmx, pmy, sv.left_cover or 0, sv.left_base or 0, sv.left_deep or 0,
        sv.right_cover or 0, sv.right_base or 0, sv.right_deep or 0,
        (goal._swerve_dir or 0) > 0 and "L" or "R", sv.tmx or -1, sv.tmy or -1,
        C.SWERVE_DEEP_WATER_SIDE and "path" or "old"))
    else
      print2(string.format(
        "SWERVE_SIDE_SCORES t=%d tank=(%d,%d) pill=(%d,%d) no scores pick=%s deep_rule=%s",
        now, tmx, tmy, pmx, pmy, (goal._swerve_dir or 0) > 0 and "L" or "R",
        C.SWERVE_DEEP_WATER_SIDE and "path" or "old"))
    end
  end
  -- C.SWERVE_AVOID_REPAIR_SIDE: the side committed at the quick repair's
  -- send while that repair runs, else the one clean unblocked side when a
  -- take blocker is damaged; nil keeps the cover pick
  -- (quick_repair.swerve_repair_side, which logs SWERVE_REPAIR_SIDE). The
  -- terrain is read fresh here, where the swerve starts.
  if C.SWERVE_AVOID_REPAIR_SIDE then
    local sc = swerve_side_scores(world, pmx, pmy, tmx, tmy, goal._is_ppt)
    local haz = sc and { left = sc.left_hazard, right = sc.right_hazard } or nil
    local d = QR.swerve_repair_side(state, world, info, goal, pmx, pmy, haz,
                                    goal._swerve_dir, now)
    if d then goal._swerve_dir = d end
  end
  goal._engage_hits = nil
  -- Re-baseline the charge defensive-swerve counters so a charge RESUMED after
  -- this swerve starts fresh (no instant re-swerve from the old accumulated hits).
  goal._charge_hits_total = nil
  goal._charge_armour      = nil
  -- Threat-driven lifecycle: the swerve starts UNLOADED and arms the first tick a
  -- shell is inside the swerve circle (or predicted to land inside it). The
  -- armed/unloaded/timeout logic lives in the swerve substate handler.
  goal._swerve_armed = nil
end

-- Clear the active goal, idle the pathfinder, and wipe ALL transient
-- attack-side state that downstream code shouldn't see after we
-- abandon. Centralises the bug class where one site clears 25
-- fields by hand and another site clears just `kind`, leaving stale
-- _shield_scan / _aim_locked / etc. to leak into the next goal that
-- happens to inherit the same goal table.
--
-- Mutates state.goal IN PLACE (preserves table identity) so callers
-- that pre-cached `local goal = state.goal` continue to see "none"
-- on subsequent reads. Only the core identity fields are kept so
-- the new goal selector can re-derive everything else cleanly.
local CORE_GOAL_FIELDS = {
  kind = true, mx = true, my = true, wx = true, wy = true,
  target_id = true,
}
-- no_urgent: when true, the resulting goal=none should NOT force an urgent
-- (this-tick) replan — it rides the normal goal timer instead. Used for
-- routine invalidations (capture_base/attack_pill target gone) where an
-- immediate expensive re-eval isn't worth it. Default (nil) keeps the
-- existing urgent-on-none behavior for genuine aborts.
local function clear_attack_goal(state, reason, no_urgent)
  -- Snapshot what we're killing BEFORE we wipe it, so the overlay can
  -- show "attack_pill/in_range_aim_finetune cleared at t=N because X".
  local kind_was = state.goal and state.goal.kind or nil
  local sub_was  = state.goal and state.goal.substate or nil
  local mx_was   = state.goal and state.goal.mx or nil
  local my_was   = state.goal and state.goal.my or nil
  -- C.FINISH_RUN: a finish run that ends here (the pill died and the take
  -- was cleared before finish_run_update saw it) still logs its exit.
  if state.goal and state.goal._finish_run then
    print2(string.format("FINISH_RUN_EXIT t=%d pill=#%s reason=goal_cleared fired=%d why=%s",
      state.tick or 0, tostring(state.goal.target_id), state.goal._fr_fired or 0,
      tostring(reason)))
  end
  if state.goal then
    for k in pairs(state.goal) do
      if not CORE_GOAL_FIELDS[k] then state.goal[k] = nil end
    end
    state.goal.kind = "none"
  else
    state.goal = { kind = "none" }
  end
  -- Blitz lifecycle: a cleared attack goal means the take ended (success or
  -- fail), so stop broadcasting our blitz standoff claim / reported distance.
  -- (goal._blitz_* fields were wiped above; the commander's roster/reject and
  -- squad_blitz_target are recomputed by squad.update each tick.)
  state.squad_blitz_engage_mx, state.squad_blitz_engage_my = nil, nil
  state.squad_blitz_engage_fx, state.squad_blitz_engage_fy = nil, nil
  state.squad_blitz_engage_deg = nil
  state.squad_blitz_in_position = nil
  state.squad_blitz_aimed = nil
  state.squad_blitz_bd = nil
  state._blitz_reject = nil   -- soldier's rejected-standoff set (parallel negotiation)
  -- C.BLITZ_NOSPOT_RENEGOTIATE: the engage spot just went, so the accept that
  -- was given FOR that spot goes too. squad.update then negotiates again (a
  -- fresh bes, checked by the commander's arbiter) instead of re-committing
  -- with no spot and self-scanning (20260925_134920 bot2 t=3044-3079).
  if C.BLITZ_NOSPOT_RENEGOTIATE and state.squad_blitz_accepted then
    print2(string.format("BLITZ_ACCEPT_DROP t=%d C%s -- attack goal cleared (%s), renegotiate",
      state.tick or 0, tostring(state.squad_blitz_accepted), tostring(reason)))
    state.squad_blitz_accepted = nil
    state._blitz_commit_tick   = nil
  end
  if state.pf then state.pf.status = "idle" end
  -- Auto-derive a caller location if the call site didn't pass a reason,
  -- so the overlay still tells you which line cleared the goal.
  local r = reason
  if not r then
    local info = debug.getinfo(2, "Sl")
    if info then r = string.format("(no reason) called from %s:%d",
                                   info.short_src or "?", info.currentline or 0)
    else r = "(no reason)" end
  end
  state._last_attack_clear = {
    tick = state.tick or 0,
    reason = r,
    kind_was = kind_was, sub_was = sub_was,
    mx_was = mx_was, my_was = my_was,
  }
  -- Mark whether the resulting goal=none may ride the timer (no_urgent) or
  -- must replan immediately. Set on every clear so an urgent abort right
  -- after a non-urgent clear correctly re-enables urgency.
  state._clear_no_urgent = no_urgent and true or nil
  if reason and BRAIN_DEBUG_MODE then
    print(string.format("[clear_attack_goal] %s", reason))
  end
  -- Same reason in the print2 log (print() above is invisible there; the
  -- reason used to live only in the recording's panel via _last_attack_clear).
  if BRAIN_DEBUG_MODE then
    print2(string.format("ATTACK_CLEARED t=%d %s/%s @(%s,%s) why: %s",
      state.tick or 0, tostring(kind_was), tostring(sub_was),
      tostring(mx_was), tostring(my_was), r))
  end
end
M.clear_attack_goal = clear_attack_goal

-- Stamp a fresh-kill pickup claim: WE just dropped pill `id` to 0 armour.
-- goals.lua Override 3b force-wins capture_pill on this id, overriding
-- refuel/flee/survival entirely (no armour gate). Dedups by id (re-stamping
-- the same kill just refreshes the kill_tick). Cleared on capture / in_tank /
-- TTL expiry by the override, and on tank death by squad.reset_blitz_state.
--
-- Count the tanks COMMITTED to blitzing THIS pill right now: self + every active
-- ally broadcasting attack_pill on the same target that is past negotiation and
-- not dead.  Mirrors squad.blitz_members' field access + dead test
-- (squad.lua blitz_members) but WITHOUT the role/commander filter -- a blitz on
-- one pill can draw tanks from more than one squad, and every body on it counts.
-- Used by the "blitz only when hit" hold (blitz_commit_hold) and by the kill
-- claim's blitz size (kill_blitz_size below).
local function blitz_party_count(state, now, self_pn, target_id)
  local n = 1                                   -- self
  if not target_id then return n end
  local dead = state.tank_dead_at
  for pn, slot in ally_state.iter_active(now, C.SQUAD_ALLY_MAX_AGE or 1750) do
    if pn ~= self_pn then
      local h = slot.info
      local is_dead = dead and dead[pn] and dead[pn] > (slot.last_tick or 0)
      if not is_dead and h.goal == "attack_pill"
         and tonumber(h.target or "") == target_id and h.sqst ~= "nego" then
        n = n + 1
      end
    end
  end
  return n
end

-- Blitz size for a kill claim on pill `id` (KILL_PICKUP_PAIR_MIN_SQUAD). The
-- largest party this bot knew for the take: the per-tick running max that
-- update_attack_substate keeps on the goal (goal._kp_party_max) and a live
-- count now. 1 when our goal is not a blitz attack_pill on this pill (a solo
-- take). Read from the GOAL before clear_attack_goal wipes it, so the size
-- survives the squad breaking up right after the kill. Every committed member
-- counts the same set of tanks, so claimers normally agree on the size.
local function kill_blitz_size(state, id, now)
  local g = state.goal
  if not (g and g.kind == "attack_pill" and g.target_id == id) then return 1 end
  local n = g._kp_party_max or 1
  if g._blitz or g._blitz_committed then
    local live = blitz_party_count(state, now, state.player_number or -1, id)
    if live > n then n = live end
  end
  return n
end
M.kill_blitz_size = kill_blitz_size

local function mark_kill_pickup(state, id, mx, my, now)
  if not C.KILL_PICKUP_ENABLED then return end
  if not id or id < 0 then return end
  -- Blitz size, only while the pair rule is on (keel: no scan, no field read).
  local sz = nil
  if (C.KILL_PICKUP_PAIR_MIN_SQUAD or 0) > 0 then sz = kill_blitz_size(state, id, now) end
  local kp = state.kill_pickup
  if kp and kp.id == id then
    kp.kill_tick = now; kp.mx = mx; kp.my = my
    -- Re-stamp (e.g. swerve done): keep the LARGEST size seen. By now the
    -- other members may already be on capture_pill, so a fresh count is low.
    if sz and sz > (kp.squad_n or 1) then kp.squad_n = sz end
    if C.KILL_PICKUP_CLAIM_CHAIN and not kp.chain then
      kp.chain = require("pt2_claim").chain_partners(state, id)
    end
    return
  end
  -- created_tick = first time we claimed THIS pill (absolute commitment cap,
  -- since the grabber refreshes kill_tick while driving in). kill_tick is the
  -- rolling TTL anchor. squad_n = blitz size at kill time (1 = solo / rule off).
  -- chain (KILL_PICKUP_CLAIM_CHAIN) = the other pills of the double take we
  -- sent on "/info pch"; the claim covers them too while they are dead.
  local chain = nil
  if C.KILL_PICKUP_CLAIM_CHAIN then chain = require("pt2_claim").chain_partners(state, id) end
  state.kill_pickup = { id = id, mx = mx, my = my, kill_tick = now, created_tick = now,
                        squad_n = sz or 1, chain = chain }
end
M.mark_kill_pickup = mark_kill_pickup

-- Post-kill handoff. The pill we were taking is dead and the swerve has run its
-- course, so hand the goal STRAIGHT to capture_pill on that same pill instead of
-- dropping to goal=none and trusting the next replan to re-derive it. The gap
-- was real: goal=none only replans once REPLAN_MIN_INTERVAL is up, and refuel /
-- flee can win that competition and walk us off a free body we just paid shells
-- for. Installing the goal here costs nothing and closes the gap.
--
-- This does NOT take the decision away from goal_selection: we also raise
-- _force_replan_reason, so the very next tick runs a full replan and Override 3b
-- re-derives the claim with its ally handoff (lowest capture_pill score grabs),
-- its TTL, and its unreachable way-out. This just decides what we do MEANWHILE.
--
-- Refuses, leaving goal=none and the normal selector to sort it out, when:
--   * mark_kill_pickup declined the claim (no target id, or feature off), so
--     Override 3b has nothing to continue with,
--   * the pill is gone from world.pills, alive again, or already in a tank —
--     a carried pill is not capturable and its (mx,my) is stale,
--   * an ally is already broadcasting capture_pill on this pill id: they are
--     driving in on it, and we don't contest a take already under way.
-- The pill_suicider role needs no special case — capture_pill is in
-- goals.lua's SUICIDER_EXEMPT_KINDS (x1), so scooping the pills it kills is
-- part of the job and carries no role multiplier.
local function handoff_to_capture_pill(state, world, info, pid, now)
  if not C.KILL_PICKUP_ENABLED then return false end
  if not pid or pid < 0 then return false end
  local kp = state.kill_pickup
  if not (kp and kp.id == pid) then return false end
  local p = world.pills and world.pills[pid]
  if not p or (p.health or 0) ~= 0 or p.in_tank or p.carrier or p._synth_carry then
    return false
  end
  local self_pn = info.player_number
  -- Pair pickup (KILL_PICKUP_PAIR_MIN_SQUAD): a big enough blitz keeps TWO
  -- capturers, so we skip only when `keep` allies are already capturing it.
  local keep = 1
  local pair_min = C.KILL_PICKUP_PAIR_MIN_SQUAD or 0
  if pair_min > 0 and (kp.squad_n or 1) >= pair_min then keep = 2 end
  local n_on = 0
  for apn, slot in ally_state.iter_active(now, C.SQUAD_ALLY_MAX_AGE or 1750) do
    if apn ~= self_pn then
      local si = slot.info
      if si and si.goal == "capture_pill" and tonumber(si.target) == pid then
        n_on = n_on + 1
        if n_on >= keep then
          print2(string.format("KILL_HANDOFF t=%d pill#%d SKIP — p%d already on capture_pill for it (%d on it, keep=%d squad=%d)",
            now, pid, apn, n_on, keep, kp.squad_n or 1))
          return false
        end
      end
    end
  end
  -- clear_attack_goal keeps the CORE goal fields (kind/mx/my/wx/wy/target_id)
  -- and wipes everything else, so the table is already the right shape and we
  -- mutate it in place — the decision-snapshot rollback in init.lua treats goal
  -- table IDENTITY as the decision, so we must not swap the table here.
  local g = state.goal
  g.kind      = "capture_pill"
  g.mx, g.my  = p.mx, p.my
  g.wx, g.wy  = U.m2w(p.mx), U.m2w(p.my)
  g.target_id = pid
  g.race_mode = C.CAPTURE_RACE_MODE_CAPTURE
  g.kill_grab = true
  state.goal_set_tick = now
  state._force_replan_reason = state._force_replan_reason or "kill_handoff"
  print2(string.format("KILL_HANDOFF t=%d pill#%d @(%d,%d) -> capture_pill (post-swerve)",
    now, pid, p.mx, p.my))
  return true
end
M.handoff_to_capture_pill = handoff_to_capture_pill   -- exported for tests
-- Pill-suicider post-kill handoff. A suicider NEVER swerves, in any situation,
-- so where a normal tank enters the "kill" swerve the tick its pill dies and
-- runs the capture handoff when that swerve FINISHES, the suicider runs the
-- same handoff immediately — no swerve, straight from firing to driving onto
-- the body.
--
-- Mirrors the pill-dead branch of the swerve-completion block exactly:
-- mark_kill_pickup -> clear_attack_goal -> handoff_to_capture_pill, with the
-- same fallback print when the handoff refuses (ally already capturing, pill
-- carried/gone) and the same command_goal semantics — that branch does NOT
-- release state.command_goal on a dead pill (only the pill-ALIVE exits do), so
-- neither do we. _swerve_* bookkeeping is deliberately not written: those
-- fields are read only by the swerve substate handler and the hud_swerve_debug
-- overlay, and clear_attack_goal wipes the whole goal on the next line anyway.
--
-- Callers MUST `return` immediately after calling this: clear_attack_goal
-- mutates state.goal in place (kind="none", every other field wiped), so the
-- caller's cached `goal` local is no longer an attack_pill goal.
-- reason: why we skip the kill swerve and go straight to capture -- either a
-- pill_suicider (default) or, under BLITZ_SWERVE_ONLY_WHEN_HIT, an undamaged
-- committed 3+ blitzer (reason="blitz_hold"): same "commit onto the corpse, no
-- dodge" behaviour, its dodge returns only once it is hit.
local function suicider_kill_handoff(goal, state, world, info, now, site, reason)
  reason = reason or "pill_suicider"
  local pid = goal.target_id
  local gmx, gmy = goal.mx, goal.my
  mark_kill_pickup(state, pid, gmx, gmy, now)
  clear_attack_goal(state, "pill dead, " .. reason .. ": straight to capture")
  local took = handoff_to_capture_pill(state, world, info, pid, now)
  if took then
    print(string.format(TAG ..
      " ATTACK: pill dead, %s: straight to capture (site=%s) — taking capture_pill on it", reason, site))
  else
    print(string.format(TAG ..
      " ATTACK: pill dead, %s: straight to capture (site=%s) — releasing to capture_pill", reason, site))
  end
  if BRAIN_DEBUG_MODE then
    print2(string.format("SWERVE_SKIP t=%d site=%s reason=%s pill_dead=1 handoff=%s pill=(%s,%s) tid=%s",
      now, site, reason, tostring(took), tostring(gmx), tostring(gmy), tostring(pid)))
  end
end
M.suicider_kill_handoff = suicider_kill_handoff   -- exported for tests

-- C.SWERVE_KILL_SKIP (Andrew, 2026-12-18): no "kill" swerve when nothing is
-- coming. At a pill-dead kill swerve entry, count the hostile/neutral shells
-- that WILL hit the tank: the same danger.shells_incoming_near test the
-- swerve lifecycle uses to ARM (threat = true). If the count is
-- <= C.SWERVE_KILL_SKIP_MAX_SHELLS, skip the swerve and run the same
-- pill-dead handoff a swerve finish runs (suicider_kill_handoff: mark_kill_
-- pickup -> clear_attack_goal -> handoff_to_capture_pill), so capture_pill
-- starts this tick and can shoot a builder that comes to rebuild the pill.
-- Defensive swerves (pill alive) never come here.
-- hvm20 g29 bot0 brain t=30368: p0 killed #14 at (117,121) from (122,116);
-- the kill swerve never armed (no shell came) and ran out at t=30418 (50
-- ticks) while the enemy builder at (117,122) rebuilt it.
-- Returns true when it took the handoff; the caller must `return` then
-- (clear_attack_goal wiped the goal).
local function kill_swerve_skip(goal, state, world, info, now, site)
  if not C.SWERVE_KILL_SKIP then return false end
  local max = C.SWERVE_KILL_SKIP_MAX_SHELLS or 2
  local _, detail = danger.shells_incoming_near(info, info.tankx, info.tanky)
  local n = 0
  for i = 1, #detail do
    if detail[i].threat then n = n + 1 end
  end
  if n > max then
    if BRAIN_DEBUG_MODE then
      print2(string.format("SWERVE_SKIP_NO t=%d site=%s mode=kill shells=%d max=%d -> swerve",
        now, tostring(site), n, max))
    end
    return false
  end
  if BRAIN_DEBUG_MODE then
    print2(string.format("SWERVE_SKIP t=%d site=%s mode=kill shells=%d max=%d tid=%s -> capture",
      now, tostring(site), n, max, tostring(goal.target_id)))
  end
  suicider_kill_handoff(goal, state, world, info, now, site, "no_threat")
  return true
end
M.kill_swerve_skip = kill_swerve_skip   -- exported for tests

-- =========================================================================
-- GET_PILL_BLOCKERS (Andrew, 2026-12-04, experiment; C.GET_PILL_BLOCKERS).
-- A step of an attack_pill take, run once from plan_position when the plan
-- is known, is not a blitz, and we carry fewer than PPT_PILL_BLOCKERS_MAX
-- pills. It fetches our own worst placed pill near the tank as a blocker,
-- then resumes the take on the SAME target and plans again with it.
-- The fetch is the EXISTING capture_pill goal with goal._for_take = the take's
-- target id. It is a local capture, not a reposition: no team vote and no
-- placement afterwards. The shoot-down of our own (live) pill reuses the
-- reposition shoot phase (steering.lua reposition_steer, gate widened to
-- _for_take, vote skipped); the pickup is the normal capture pickup.
-- While it runs, our own repair of the pill is blocked (init.lua
-- _reposition_block) and its tile goes out on pblk (current_blocker_tiles).
-- state._gpb holds the fetch; M.gpb_tick ends it (one result line per exit).
--   Eligible: our deployed pills within GET_PILL_BLOCKERS_RANGE tiles of the
--   tank (euclidean), BACK role, or FRONT role with another friendly pill
--   within GET_PILL_BLOCKERS_FRONT_NEIGHBOUR_TILES; never aggro / utility,
--   the target, a take blocker (_in_use / _take_pend), an ally's reposition
--   pill, or a pill with an enemy tank or a hostile / neutral pill within
--   PILL_FIRE_RANGE of it. Worst placed = the LOWEST reposition position
--   score (goals.reposition_pos_terms, "lower = more worth moving").
-- Off when a human ally plays (the reposition gate, goals.lua
-- eval_reposition_pill): a fetch moves our pill like a reposition does.
-- Every function here runs only with the knob on (M.gpb_team also runs with
-- C.GPB_TEAM_CAP alone: init.lua marks held pills for the portfolio counts).
-- 2026-12-05 (Andrew): C.GPB_RANGE_TANK_OR_TARGET (in range of the tank OR
-- the target), C.GPB_SOLO_BLITZ (a blitz is 2+ tanks), C.GPB_TEAM_CAP (team
-- cap on pills held as take blockers, M.gpb_team).
-- =========================================================================

-- Shells the take still needs after the fetch: the target's HP + reserve.
function M.gpb_shells_need(world, tid)
  local tp = tid and world.pills and world.pills[tid]
  return ((tp and tp.health) or 0) + (C.SHELL_RESERVE or 0)
end

-- Another live friendly / allied deployed pill within r tiles (euclidean).
function M.gpb_has_neighbour(world, pid, p, r)
  local r2 = r * r
  for oid, op in pairs(world.pills) do
    if oid ~= pid and (op.owner == "friendly" or op.owner == "allied")
       and (op.health or 0) > 0 and not op.in_tank then
      local dx, dy = op.mx - p.mx, op.my - p.my
      if dx * dx + dy * dy <= r2 then return true end
    end
  end
  return false
end

-- An enemy tank or a live hostile / neutral pill within r tiles of p.
-- Our own view only: state.perc.enemy_tanks and world.pills.
function M.gpb_covered(state, world, p, r)
  local r2 = r * r
  for _, et in ipairs((state.perc and state.perc.enemy_tanks) or {}) do
    if et.mx and et.my then
      local dx, dy = et.mx - p.mx, et.my - p.my
      if dx * dx + dy * dy <= r2 then return "tank" end
    end
  end
  for _, hp in pairs(world.pills) do
    if (hp.owner == "hostile" or hp.owner == "neutral")
       and (hp.health or 0) > 0 and not hp.in_tank then
      local dx, dy = hp.mx - p.mx, hp.my - p.my
      if dx * dx + dy * dy <= r2 then return "pill" end
    end
  end
  return nil
end

-- Every eligible pill (every rule but shells), best placed first: the
-- LOWEST reposition position score, ties the nearer pill (tank distance),
-- then the lower id. Each entry: pid, mx, my, cat, score, d, src, hp and
-- sh_ok (the 1-blocker shells rule below). Also returns the portfolio counts
-- and targets the scan used. tid = the take's target.
function M.gpb_cands(state, world, info, tid, now)
  local PP = require("pill_portfolio")
  local G  = require("goals")
  local tmx = bit.rshift(info.tankx, 8)
  local tmy = bit.rshift(info.tanky, 8)
  local range  = C.GET_PILL_BLOCKERS_RANGE or 10
  -- C.GPB_RANGE_TANK_OR_TARGET: also in range of the take's target pill.
  local tgp = C.GPB_RANGE_TANK_OR_TARGET and tid and world.pills[tid] or nil
  local gmx, gmy = tgp and tgp.mx, tgp and tgp.my
  local nb_r   = C.GET_PILL_BLOCKERS_FRONT_NEIGHBOUR_TILES or 3
  local fire_r = C.PILL_FIRE_RANGE or 8
  local need   = M.gpb_shells_need(world, tid)
  -- The same inputs eval_reposition_pill's scan feeds reposition_pos_terms.
  -- peek: read roles without writing the role cache.
  local counts  = PP.counts(world, now, true)
  local targets = PP.targets(counts.back + counts.front + counts.aggro + counts.utility)
  local enemy_tanks = (state.perc and state.perc.enemy_tanks) or {}
  local tank_radius = C.PILL_FIRE_RANGE + (C.PILL_REPOSITION_ENEMY_TANK_PAD or 5)
  local enemy_act   = state._repo_enemy_activity or {}
  local ally_dem    = state._ally_demolish_tiles
  local list = {}
  for pid, p in pairs(world.pills) do
    if p.owner == "friendly" and (p.health or 0) > 0 and not p.in_tank
       and pid ~= tid and not p._in_use and not p._take_pend
       and not U.repos_human_hold(info, p, now)
       and not (ally_dem and ally_dem[p.my * C.MAP_W + p.mx]) then
      local dx, dy = p.mx - tmx, p.my - tmy
      local d = math.sqrt(dx * dx + dy * dy)
      local src = (d <= range) and "tank" or nil
      if gmx then
        local ex, ey = p.mx - gmx, p.my - gmy
        if ex * ex + ey * ey <= range * range then
          src = src and "both" or "target"
        end
      end
      if src then
        local cat = PP.role_of(p, now, false, true)
        local ok = (cat == "back")
                   or (cat == "front" and M.gpb_has_neighbour(world, pid, p, nb_r))
        if ok and M.gpb_covered(state, world, p, fire_r) then ok = false end
        if ok then
          local pos = G.reposition_pos_terms(state, world, pid, p, cat, counts, targets,
                                             enemy_tanks, tank_radius, enemy_act)
          list[#list + 1] = { pid = pid, mx = p.mx, my = p.my, cat = cat, score = pos,
                              d = d, src = src, hp = p.health or 0,
                              sh_ok = (info.shells or 0) - (p.health or 0) >= need }
        end
      end
    end
  end
  -- Ties: the nearer pill, then the lower id (no walk-order effect).
  table.sort(list, function(a, b)
    if a.score ~= b.score then return a.score < b.score end
    if a.d ~= b.d then return a.d < b.d end
    return tostring(a.pid) < tostring(b.pid)
  end)
  return list, counts, targets
end

-- The eligible pill with the lowest reposition position score, or nil and
-- the skip reason ("none_in_range" / "no_shells"). tid = the take's target.
-- Shells (the ONLY shells check, at pick time): after we shoot this pill
-- down from its current health (our own view), the shells left must still
-- cover the target: shells - pill_health >= target_health + SHELL_RESERVE.
function M.gpb_pick(state, world, info, tid, now)
  local list = M.gpb_cands(state, world, info, tid, now)
  for _, c in ipairs(list) do
    if c.sh_ok then return c end
  end
  if #list > 0 then return nil, "no_shells" end
  return nil, "none_in_range"
end

-- C.GPB_TEAM_CAP: pills our team holds as take blockers, and our team's pills.
-- Our own view plus the team broadcasts only (ally_state: goal, target,
-- carry=, pblk). Per team bot:
--   held  = its carried pills, up to PPT_PILL_BLOCKERS_MAX, while it is on an
--           attack_pill take or a fetch (carried pills a take drops as
--           blockers; pills a fetch already picked up);
--   fetch = 1 while a fetch runs (ours: state._gpb or a capture_pill with
--           _for_take; an ally's: a capture_pill of a team pill whose tile is
--           on its pblk, as current_blocker_tiles sends it).
-- in_use = the sum of held + fetch. team_pills = live placed friendly pills +
-- carried friendly / allied pills (as PP.counts sees them).
-- Returns in_use, team_pills, cap, held (set of carried pill ids held for a
-- take, the lowest ids first; init.lua marks them _blk_held for PP.counts).
function M.gpb_team(state, world, info, now)
  local max = C.PPT_PILL_BLOCKERS_MAX or 2
  local self_pn = info.player_number
  local in_use, team_pills = 0, 0
  local carried_by = {}   -- pn -> sorted list of carried pill ids
  for id, p in pairs(world.pills) do
    if p.in_tank then
      if p.owner == "friendly" or p.owner == "allied" then
        team_pills = team_pills + 1
        local pn = p.owner_player
        if pn then
          local l = carried_by[pn]
          if not l then l = {}; carried_by[pn] = l end
          l[#l + 1] = id
        end
      end
    elseif p.owner == "friendly" and (p.health or 0) > 0 then
      team_pills = team_pills + 1
    end
  end
  local held = nil
  local function hold(pn, n_carried)
    local n = math.min(n_carried, max)
    in_use = in_use + n
    local l = carried_by[pn]
    if l and n > 0 then
      table.sort(l, function(a, b) return tostring(a) < tostring(b) end)
      held = held or {}
      for i = 1, math.min(n, #l) do held[l[i]] = true end
    end
  end
  -- Us.
  local g = state.goal
  -- A refuel step (C.GPB_REFUEL_FIRST / C.GPB_TWO_WITH_REFUEL) fetches no
  -- pill: it counts as a fetch only when a fetch may follow it (rerun); its
  -- carried pills stay held.
  local gf = state._gpb
  local fetching = (gf ~= nil and (gf.phase ~= "refuel" or gf.rerun ~= nil))
                   or (g and g.kind == "capture_pill" and g._for_take ~= nil)
  if fetching then in_use = in_use + 1 end
  if fetching or gf ~= nil or (g and g.kind == "attack_pill") then
    hold(self_pn, info.carried_pills or 0)
  elseif C.REPOSITION_DOUBLE == true and state._repo_dbl
         and state._repo_dbl.phase ~= "p1" then
    -- C.REPOSITION_DOUBLE: the pair's pills in our tank are in use while
    -- carried (counted, not marked _blk_held: they stay utility for the
    -- placement that follows). Our own view only.
    in_use = in_use + math.min(info.carried_pills or 0, max)
  end
  -- Allies (their broadcasts).
  local dead = state.tank_dead_at
  for pn, slot in ally_state.iter_active(now, C.SQUAD_ALLY_MAX_AGE or 1750) do
    local h = slot.info
    if pn ~= self_pn and h
       and not (dead and dead[pn] and dead[pn] > (slot.last_tick or 0)) then
      local ncar = 0
      if h.carry then
        for _ in tostring(h.carry):gmatch("%d+") do ncar = ncar + 1 end
      end
      local afetch = false
      if h.goal == "capture_pill" and h.pblk then
        local tp = world.pills[tonumber(h.target or "")]
        if tp and tp.owner == "friendly" and not tp.in_tank and tp.mx then
          local key = tostring(tp.my * 256 + tp.mx)
          for s in string.gmatch(h.pblk, "%d+") do
            if s == key then afetch = true; break end
          end
        end
      end
      if afetch then in_use = in_use + 1 end
      if afetch or h.goal == "attack_pill" then hold(pn, ncar) end
    end
  end
  local cap = math.floor(team_pills * (C.GPB_TEAM_CAP_FRAC or 0.25))
  return in_use, team_pills, cap, held
end

-- One line per decision. g = the fetch (state._gpb) or nil for a skip.
-- tm = the team cap numbers ({ in_use, team_pills, cap }) or nil;
-- bn = the blitz party count when C.GPB_SOLO_BLITZ let a solo blitz fetch.
function M.gpb_log(now, tid, g, result, info, tm, bn)
  if not BRAIN_DEBUG_MODE then return end
  tm = tm or (g and g.tm)
  bn = bn or (g and g.blitz_n)
  local ex = ""
  if tm then
    ex = string.format(" in_use=%d team_pills=%d cap=%d", tm.in_use, tm.team_pills, tm.cap)
  end
  if bn then ex = ex .. string.format(" blitz_n=%d", bn) end
  if g then
    print2(string.format(
      "GET_PILL_BLOCKERS t=%d pill#%s cat=%s score=%.0f d=%.1f src=%s result=%s target=#%s carried=%d shells=%d left=%d%s",
      now, tostring(g.pid), tostring(g.cat), g.score or 0, g.d or 0, tostring(g.src),
      result, tostring(tid), info.carried_pills or 0, info.shells or 0, g.left or 0, ex))
  else
    print2(string.format(
      "GET_PILL_BLOCKERS t=%d target=#%s skip=%s carried=%d shells=%d%s",
      now, tostring(tid), result, info.carried_pills or 0, info.shells or 0, ex))
  end
end

-- C.GPB_SOLO_BLITZ: tanks on the blitz of pill tid (us + allies on it past
-- negotiation, blitz_party_count), or nil when the knob is off or we are a
-- committed soldier (never solo). A count of 1 = no blitz for the fetch.
function M.gpb_blitz_n(state, info, tid, now)
  if not C.GPB_SOLO_BLITZ or state.squad_blitz_accepted then return nil end
  return blitz_party_count(state, now, info.player_number or -1, tid)
end

-- A soldier's "is my commander still on this take?" test: it has a
-- commander (squad_cmdr), the commander's tank is not dead since its last
-- message, and its broadcast goal is attack_pill on our pill. blitz_wait
-- uses it; with C.BLITZ_CANCEL_CLEARS_ACCEPT the plan_position / approach
-- drop check uses it too (bug found in blitz_safety_S2 Dec 8 2026).
function M.blitz_cmdr_on_take(state, target_id)
  local cmdr  = state.squad_cmdr
  local cslot = cmdr and ally_state.get(cmdr) or nil
  local cdead = cmdr and state.tank_dead_at and state.tank_dead_at[cmdr]
                and cslot and state.tank_dead_at[cmdr] > (cslot.last_tick or 0)
  local con_take = cslot and cslot.active and cslot.info
                   and cslot.info.goal == "attack_pill"
                   and tonumber(cslot.info.target or "") == target_id
  return (cmdr and not cdead and con_take) and true or false
end

-- C.BLITZ_CANCEL_CLEARS_ACCEPT (PR #664 review round 6, finding 2): the
-- commander's bac accept list names self_pn and is fresh (no older than
-- ally_state.HS_KEEP_TICKS.bac), the live signal squad.update trusts when
-- the /info state goal is stale. The commander sends bac each tick only
-- while its goal is a take (squad.update, commander branch). A goal that
-- names a different pill wins: the commander moved to that take.
function M.blitz_cmdr_accepts_us(state, target_id, self_pn, now)
  local cmdr  = state.squad_cmdr
  local cslot = cmdr and ally_state.get(cmdr) or nil
  if not (cslot and cslot.active and cslot.info and self_pn and now) then return false end
  if state.tank_dead_at and state.tank_dead_at[cmdr]
     and state.tank_dead_at[cmdr] > (cslot.last_tick or 0) then return false end
  local bac = cslot.info.bac
  local bt  = cslot.hs and cslot.hs.bac
  if not bac or not bt or now - bt > ally_state.HS_KEEP_TICKS.bac then return false end
  local g = cslot.info.goal
  if (g == "attack_pill" or g == "capture_pill")
     and tonumber(cslot.info.target or "") ~= target_id then return false end
  for s in tostring(bac):gmatch("%d+") do
    if tonumber(s) == self_pn then return true end
  end
  return false
end

-- plan_position's blitz adopt test, shared with the fetch's blitz check
-- (M.gpb_tick): this take's target is the squad's blitz target.
function M.blitz_adopt_ready(state, target_id, blitz_solo)
  return state.squad_blitz_target and target_id == state.squad_blitz_target
         and not blitz_solo
end

-- Make g (state.goal, mutated in place) the fetch of pill f for take f.tid.
local function gpb_aim(g, f)
  g.kind      = "capture_pill"
  g._for_take = f.tid
  g.mx, g.my  = f.mx, f.my
  g.wx, g.wy  = U.m2w(f.mx), U.m2w(f.my)
  g.target_id = f.pid
  g.substate  = nil
end

-- ── GET_PILL_BLOCKERS refuel step and 2 blockers (Andrew, 2026-12-05) ────
-- C.GPB_REFUEL_FIRST: a "no_shells" skip goes to a usable base first, tops
-- shells up, and resumes the take; GET_PILL_BLOCKERS decides once more then.
-- C.GPB_TWO_WITH_REFUEL: fetch 2 pills, top shells up at a near base, then
-- take with 2 blockers (M.gpb_two_check). The refuel step is the existing
-- refuel_at_base goal, made IN PLACE (as the fetch is) with _for_take = the
-- take's target, so the replan hold (M.gpb_hold) keeps it and it is not an
-- abandoned take. state._gpb.phase = "refuel" while it runs; it ends on full
-- shells (M.gpb_tick, or init.lua's refuel release), a dry base (init.lua),
-- GPB_REFUEL_TIMEOUT_TICKS, or preemption.

-- A usable friendly base to top shells up at, our own view only:
--   friendly; not blocked; no fresh pool-1 reject (cost_cache "1:id":
--   depleted / pad beside a pill / ally claim / ...); the refuel stock rules
--   (U.refuel_base_verdict, usable stock per C.REFUEL_BASE_USABLE_STOCK); a
--   fresh stock reading gives >= need_sh shells; no live hostile / neutral
--   pill within PILL_FIRE_RANGE (euclidean) of the base; reachable on our
--   Dijkstra field. trip = euclidean tiles (fx,fy) -> base -> (tx,ty).
-- Returns id, base, trip of the shortest trip (ties: lower id), or nil and
-- the reason the last base failed ("no_base" when there is none at all).
function M.gpb_base(state, world, info, now, fx, fy, tx, ty, need_sh)
  local fire_r2 = (C.PILL_FIRE_RANGE or 8) ^ 2
  local stale = C.REFUEL_OBS_STALE or 500
  local best_id, best_b, best_trip
  local why = "no_base"
  for id, b in pairs(world.bases or {}) do
    if b.owner == "friendly" and b.mx and b.my then
      local r
      local bk = U.mkey(b.mx, b.my)
      if state.blocked and state.blocked[bk] and now < state.blocked[bk] then r = "base_blocked" end
      local ce = state.cost_cache and state.cost_cache["1:" .. tostring(id)]
      if not r and ce and ce._reject and now - (ce.tick or 0) < stale then r = "base_reject" end
      if not r and U.refuel_base_verdict(b, false, true, now) then r = "base_stock" end
      if not r and b.obs_tick and now - b.obs_tick < stale
         and U.base_usable_shells(b.obs_shells) < need_sh then
        r = "base_stock"
      end
      if not r then
        for _, hp in pairs(world.pills) do
          if (hp.owner == "hostile" or hp.owner == "neutral")
             and (hp.health or 0) > 0 and not hp.in_tank and hp.mx then
            local dx, dy = hp.mx - b.mx, hp.my - b.my
            if dx * dx + dy * dy <= fire_r2 then r = "base_pill"; break end
          end
        end
      end
      if not r then
        local c = cpf.smart_cost_dij_only(cpf.KIND_NORMAL, b.mx, b.my, (info.inboat and 1) or 0)
        if not c or c >= 1e29 then r = "base_path" end
      end
      if r then
        why = r
      else
        local trip = U.edist(fx, fy, b.mx, b.my) + U.edist(b.mx, b.my, tx, ty)
        if not best_trip or trip < best_trip
           or (trip == best_trip and tostring(id) < tostring(best_id)) then
          best_id, best_b, best_trip = id, b, trip
        end
      end
    end
  end
  if best_id then return best_id, best_b, best_trip end
  return nil, why
end

-- C.GPB_TWO_WITH_REFUEL: the 2-blocker checks, once at the fetch start, in
-- Andrew's order: cap (room for 2: PPT_PILL_BLOCKERS_MAX - carried and the
-- team cap), pill2 (the best placed other eligible pill within
-- GET_PILL_BLOCKERS_RANGE of the 1st), fuel (M.gpb_base from the 2nd pill to
-- the standoff point, or the target with no standoff, need = shells to full
-- after both shoot-downs; trip <= GPB_TWO_REFUEL_TRIP_TILES), front (placed
-- front pills after both are taken >= front target - 1); then shells for the
-- 1st shoot-down (else the first step cannot run). list / counts / targets
-- from M.gpb_cands. Returns r (always: the log fields) and "ok" or the first
-- failed check.
function M.gpb_two_check(state, world, info, tid, goal, now, tm, carried, list, counts, targets)
  local max = C.PPT_PILL_BLOCKERS_MAX or 2
  local room = max - carried
  if tm then room = math.min(room, tm.cap - tm.in_use) end
  local r = {}
  if room < 2 then return r, "cap" end
  local p1 = list[1]
  if not p1 then return r, "none_in_range" end
  local range = C.GET_PILL_BLOCKERS_RANGE or 10
  local p2
  for i = 2, #list do
    local c = list[i]
    if U.edist(c.mx, c.my, p1.mx, p1.my) <= range then p2 = c; break end
  end
  if not p2 then return r, "pill2" end
  r.p1, r.p2 = p1, p2
  r.pill2_d = U.edist(p2.mx, p2.my, p1.mx, p1.my)
  local nf = ((p1.cat == "front") and 1 or 0) + ((p2.cat == "front") and 1 or 0)
  r.front, r.front_t = (counts.front or 0) - nf, targets.front or 0
  local tp = world.pills[tid]
  local tx = goal.standoff_mx or (tp and tp.mx) or goal.mx
  local ty = goal.standoff_my or (tp and tp.my) or goal.my
  r.tx, r.ty = tx, ty
  local shells = info.shells or 0
  local full = C.TANK_FULL_SHELLS or 40
  local need_sh = full - math.max(0, shells - p1.hp - p2.hp)
  local bid, b, trip = M.gpb_base(state, world, info, now, p2.mx, p2.my, tx, ty, need_sh)
  if not bid then return r, b end
  r.base_id, r.base, r.trip = bid, b, trip
  if trip > (C.GPB_TWO_REFUEL_TRIP_TILES or 40) then return r, "trip" end
  if r.front < r.front_t - 1 then return r, "front" end
  if shells < p1.hp then return r, "shells_p1" end
  return r, "ok"
end

-- GPB_PLAN: one line per fetch decision (with C.GPB_REFUEL_FIRST or
-- C.GPB_TWO_WITH_REFUEL on). n = blockers planned (0, 1, 2); why = "ok" or
-- the first failed check (n=0: the skip reason); step = what starts now.
function M.gpb_plan_log(now, tid, n, why, r, info, step)
  if not BRAIN_DEBUG_MODE then return end
  r = r or {}
  print2(string.format(
    "GPB_PLAN t=%d target=#%s n=%d why=%s base=#%s trip=%s pill2_d=%s front=%s/%s shells=%d step=%s",
    now, tostring(tid), n, tostring(why), tostring(r.base_id or "-"),
    r.trip and string.format("%.1f", r.trip) or "-",
    r.pill2_d and string.format("%.1f", r.pill2_d) or "-",
    tostring(r.front or "-"), tostring(r.front_t or "-"), info.shells or 0, tostring(step)))
end

-- GPB_REFUEL: one line when the refuel step starts and one when it ends.
function M.gpb_refuel_log(now, f, what, info)
  if not BRAIN_DEBUG_MODE then return end
  print2(string.format(
    "GPB_REFUEL t=%d target=#%s base=#%s %s why=%s shells=%d goal_sh=%d armour=%d carried=%d rerun=%s",
    now, tostring(f.tid), tostring(f.base_id), what, tostring(f.rwhy), info.shells or 0,
    f.sh_goal or 0, info.armour or 0, info.carried_pills or 0, tostring(f.rerun and true or false)))
end

-- Clears our fetch marks on the pill f last fetched (own repair block +
-- demolish tile) so it can be repaired again.
function M.gpb_clear_marks(state, f)
  if not f.mx then return end
  local key = f.my * C.MAP_W + f.mx
  local rb = state._reposition_block
  if rb and rb.tiles and rb.tiles[key] then state._reposition_block = nil end
  if state._demolish_mx == f.mx and state._demolish_my == f.my then
    state._demolish_mx, state._demolish_my, state._demolish_tick = nil, nil, nil
  end
end

-- Turns g (state.goal, mutated in place) into the refuel step of fetch f at
-- base bid / b. rerun = GET_PILL_BLOCKERS decides once more when the take
-- resumes (refuel first, or the 2-pill plan cut to 1 for shells); why = the
-- step's cause (refuel_first / two / fallback).
function M.gpb_refuel_go(state, info, f, g, bid, b, now, rerun, why)
  for k in pairs(g) do
    if not CORE_GOAL_FIELDS[k] then g[k] = nil end
  end
  g.kind      = "refuel_at_base"
  g.mx, g.my  = b.mx, b.my
  g.wx, g.wy  = U.m2w(b.mx), U.m2w(b.my)
  g.target_id = bid
  g._for_take = f.tid
  g.substate  = nil
  f.phase   = "refuel"
  f.base_id = bid
  f.sh_goal = C.TANK_FULL_SHELLS or 40
  f.rerun   = rerun and true or nil
  f.rwhy    = why
  f.start   = now
  f.fg      = g
  state.goal_set_tick = now
  M.gpb_refuel_log(now, f, "start", info)
end

-- The refuel step's shell goal while it runs (state.goal is the step), else
-- nil. init.lua's refuel block reads it: the step fills to this, not to the
-- dynamic shell target, and ends through M.gpb_end, not the refuel release.
function M.gpb_refuel_shells(state)
  local f = state._gpb
  local g = state.goal
  if f and f.phase == "refuel" and g == f.fg and g.kind == "refuel_at_base" then
    return f.sh_goal
  end
  -- C.REPOSITION_DOUBLE: the pair's refuel step between pill 1 and pill 2
  -- (reposition_vote.lua) uses the same init.lua hooks.
  if not f and g and g._repo_dbl and g.kind == "refuel_at_base" then
    return g._repo_dbl_sh
  end
  return nil
end

-- After a refuel step's need is known: the refuel step from the tank to the
-- take (rerun), or nil when no usable base passes. need = shells to full.
local function gpb_refuel_from_tank(state, world, info, f, g, now, why)
  local tmx = bit.rshift(info.tankx, 8)
  local tmy = bit.rshift(info.tanky, 8)
  local full = C.TANK_FULL_SHELLS or 40
  local bid, b = M.gpb_base(state, world, info, now, tmx, tmy, f.tox or f.tmx, f.toy or f.tmy,
                            full - (info.shells or 0))
  if not bid then return nil, b end
  M.gpb_refuel_go(state, info, f, g, bid, b, now, why ~= "two", why)
  return true
end

-- Called once per take from plan_position, when the plan is ready. Answers
-- true when it turned the goal into the fetch (the caller returns).
function M.gpb_start(state, world, info, goal, now)
  goal._gpb_done = true
  local tid = goal.target_id
  -- Once per take, also when the goal table is made again for the same pill
  -- (a replan re-adopts the take): one decision per target per minute.
  -- A take resumed after a refuel step with rerun (memo.after_refuel)
  -- decides once more, and may not refuel first again.
  local memo = state._gpb_memo
  local rerun = memo and memo.tid == tid and memo.after_refuel or false
  if memo and memo.tid == tid and now - memo.tick < 6000 and not rerun then return false end
  state._gpb_memo = { tid = tid, tick = now }
  local carried = info.carried_pills or 0
  local max = C.PPT_PILL_BLOCKERS_MAX or 2
  local skip
  local chain_n = 0
  local plan_on = C.GPB_REFUEL_FIRST or C.GPB_TWO_WITH_REFUEL
  -- C.GPB_SOLO_BLITZ: a blitz with only us on it is no blitz here.
  local blitz = goal._blitz or goal._blitz_committed
  local blitz_n = blitz and M.gpb_blitz_n(state, info, tid, now) or nil
  if blitz_n and blitz_n <= 1 then blitz = false else blitz_n = nil end
  -- C.GPB_TEAM_CAP: the team's held blockers against the cap.
  local tm
  if C.GPB_TEAM_CAP then
    local iu, tp, cap = M.gpb_team(state, world, info, now)
    tm = { in_use = iu, team_pills = tp, cap = cap }
  end
  if goal._pt2 and goal._pt2.ids then
    for _ in pairs(goal._pt2.ids) do chain_n = chain_n + 1 end
  end
  -- A human ally plays: off, as reposition is (goals.lua eval_reposition_pill).
  if squad.reposition_human_blocked(state) and U.human_ally_count(info) > 0 then
    skip = "human_ally"
  elseif blitz then skip = "blitz"
  elseif chain_n >= 2 then skip = "double_take"
  elseif goal._charge_now then skip = "charge_now"
  -- A take with no wall shield plan uses no blockers (build_walls needs both).
  elseif not (goal._is_ppt and goal._shield_scan) then skip = "no_ppt"
  elseif info.inboat then skip = "inboat"
  elseif carried >= max then skip = "carrying"
  elseif tm and tm.in_use >= tm.cap then skip = "team_cap"
  end
  local f, r2, why2, refuel_b, refuel_id, refuel_trip, refuel_why
  local n = 0
  if not skip then
    local list, counts, targets = M.gpb_cands(state, world, info, tid, now)
    -- C.GPB_TWO_WITH_REFUEL: 2 blockers when every check passes.
    if C.GPB_TWO_WITH_REFUEL then
      r2, why2 = M.gpb_two_check(state, world, info, tid, goal, now, tm, carried,
                                 list, counts, targets)
      if why2 == "ok" then f = r2.p1; n = 2 end
    end
    if not f then
      for _, c in ipairs(list) do
        if c.sh_ok then f = c; n = 1; break end
      end
    end
    if not f then
      skip = (#list > 0) and "no_shells" or "none_in_range"
      -- C.GPB_REFUEL_FIRST: short of shells only -> refuel first.
      if skip == "no_shells" and C.GPB_REFUEL_FIRST and not rerun then
        local tmx = bit.rshift(info.tankx, 8)
        local tmy = bit.rshift(info.tanky, 8)
        local tpp = world.pills[tid]
        local tx = goal.standoff_mx or (tpp and tpp.mx) or goal.mx
        local ty = goal.standoff_my or (tpp and tpp.my) or goal.my
        refuel_id, refuel_b, refuel_trip = M.gpb_base(state, world, info, now, tmx, tmy, tx, ty,
                                                     (C.TANK_FULL_SHELLS or 40) - (info.shells or 0))
        if refuel_id then n = 1 else refuel_why = refuel_b; refuel_b = nil end
      end
    end
  end
  if skip then
    M.gpb_log(now, tid, nil, skip, info, tm, blitz_n)
    if not refuel_b then
      if plan_on then
        -- no_shells/<the base check that failed> when refuel first found no base
        local why = refuel_why and (skip .. "/" .. refuel_why) or skip
        M.gpb_plan_log(now, tid, 0, why, r2, info, "skip")
      end
      return false
    end
  end
  if plan_on then
    local rl = r2
    if refuel_b then
      rl = { base_id = refuel_id, trip = refuel_trip,
             front = r2 and r2.front, front_t = r2 and r2.front_t, pill2_d = r2 and r2.pill2_d }
    end
    M.gpb_plan_log(now, tid, n, why2 or "two_off", rl, info,
                   refuel_b and "refuel_first" or "fetch")
  end
  local tpp = world.pills[tid]
  local fx = {
    tid = tid, plan_n = n,
    tox = goal.standoff_mx or (tpp and tpp.mx) or goal.mx,
    toy = goal.standoff_my or (tpp and tpp.my) or goal.my,
  }
  if f then
    for k, v in pairs(f) do fx[k] = v end
  end
  f = fx
  f.tmx, f.tmy = goal.mx, goal.my
  f.left, f.got = max - carried, 0
  if tm then f.left = math.min(f.left, tm.cap - tm.in_use) end
  f.tm, f.blitz_n = tm, blitz_n
  f.start, f.carried0 = now, carried
  f.blitz_tick = now
  f.blitz_solo = goal._blitz_solo
  if n == 2 then f.p2 = r2.p2 end
  -- The take becomes a capture_pill of our own pill (or the refuel step),
  -- IN PLACE: the decision-snapshot rollback in init.lua treats goal table
  -- identity as the decision (as handoff_to_capture_pill does).
  for k in pairs(goal) do
    if not CORE_GOAL_FIELDS[k] then goal[k] = nil end
  end
  state._gpb = f
  if refuel_b then
    f.pid, f.mx, f.my = nil, nil, nil
    M.gpb_refuel_go(state, info, f, goal, refuel_id, refuel_b, now, true, "refuel_first")
    return true
  end
  gpb_aim(goal, f)
  f.fg = goal
  state.goal_set_tick = now
  M.gpb_log(now, tid, f, "start", info)
  return true
end

-- Ends the fetch (or its refuel step): logs the one result line, clears our
-- fetch marks (own repair block + demolish tile) so the pill can be
-- repaired again, and, unless another goal preempted it or we died, turns
-- the goal back into the take on the same target (pinned: _gpb_resume) in
-- plan_position. The goal is mutated in place: the fetch goal, or a "none"
-- goal left by the capture pickup. A refuel step with rerun lets
-- GET_PILL_BLOCKERS decide once more on the resumed take.
function M.gpb_end(state, world, info, now, result)
  local f = state._gpb
  if not f then
    -- C.REPOSITION_DOUBLE: init.lua ends the pair's refuel step here (full,
    -- or the base gives no more). The goal becomes "none" in place; the
    -- pair (reposition_vote.lua) goes on to pill 2 when shells cover it.
    local g = state.goal
    if g and g._repo_dbl and g.kind == "refuel_at_base" then
      for k in pairs(g) do
        if not CORE_GOAL_FIELDS[k] then g[k] = nil end
      end
      g.kind, g.mx, g.my, g.wx, g.wy, g.target_id = "none", 0, 0, 0, 0, nil
      state.goal_set_tick = now
      print2(string.format("REPO_DOUBLE t=%d refuel step end result=%s shells=%d",
             now, tostring(result), info and info.shells or 0))
    end
    return
  end
  state._gpb = nil
  if f.phase == "refuel" then
    M.gpb_refuel_log(now, f, "end result=" .. tostring(result), info)
  else
    M.gpb_log(now, f.tid, f, result, info)
    M.gpb_clear_marks(state, f)
  end
  local g = state.goal
  if result == "died" or result == "preempted" or not g then return end
  if g ~= f.fg and g.kind ~= "none" then return end
  for k in pairs(g) do
    if not CORE_GOAL_FIELDS[k] then g[k] = nil end
  end
  local tp = world and world.pills and world.pills[f.tid]
  local tmx = (tp and tp.mx) or f.tmx
  local tmy = (tp and tp.my) or f.tmy
  g.kind      = "attack_pill"
  g.mx, g.my  = tmx, tmy
  g.wx, g.wy  = U.m2w(tmx), U.m2w(tmy)
  g.target_id = f.tid
  g.substate  = "plan_position"
  g._gpb_done   = true
  g._gpb_resume = true
  if f.phase == "refuel" and f.rerun then
    g._gpb_done = nil
    state._gpb_memo = { tid = f.tid, tick = now, after_refuel = true }
  end
  state.goal_set_tick = now
end

-- C.GPB_TWO_WITH_REFUEL: after a pickup of a 2-pill plan. Pill 1: fetch the
-- planned 2nd pill if it is still eligible and our shells cover its health;
-- else 1 blocker: take now if shells cover the target, else refuel per
-- C.GPB_REFUEL_FIRST (rerun). Pill 2: the refuel step (no rerun) unless
-- shells are full. No usable base: the take resumes now ("done").
local function gpb_two_next(state, world, info, now, f, g, carried)
  if g ~= f.fg then
    for k in pairs(g) do
      if not CORE_GOAL_FIELDS[k] then g[k] = nil end
    end
    f.fg = g
  end
  local shells = info.shells or 0
  if f.got == 1 and f.p2 then
    local nf
    if f.left > 0 and carried < (C.PPT_PILL_BLOCKERS_MAX or 2) then
      for _, c in ipairs(M.gpb_cands(state, world, info, f.tid, now)) do
        if c.pid == f.p2.pid then nf = c; break end
      end
    end
    if nf and shells >= nf.hp then
      for k, v in pairs(nf) do f[k] = v end
      f.start, f.carried0 = now, carried
      gpb_aim(g, f)
      M.gpb_log(now, f.tid, f, "next", info)
      return
    end
    -- 1 blocker from here on.
    M.gpb_log(now, f.tid, f, nf and "p2_no_shells" or "p2_gone", info)
    if shells < M.gpb_shells_need(world, f.tid) and C.GPB_REFUEL_FIRST then
      M.gpb_clear_marks(state, f)
      if gpb_refuel_from_tank(state, world, info, f, g, now, "fallback") then return end
    end
    M.gpb_end(state, world, info, now, "done")
    return
  end
  -- Both pills in: top shells up, then the take with 2 blockers.
  if shells < (C.TANK_FULL_SHELLS or 40) then
    M.gpb_log(now, f.tid, f, "refuel", info)
    M.gpb_clear_marks(state, f)
    if gpb_refuel_from_tank(state, world, info, f, g, now, "two") then return end
    -- no usable base now: the take resumes with what we have
  end
  M.gpb_end(state, world, info, now, "done")
end

-- The refuel step, each think: ends on full shells, timeout, or when the
-- goal is no longer the step (preempted; a step cleared in place resumes).
local function gpb_refuel_tick(state, world, info, now)
  local f = state._gpb
  local g = state.goal
  if g ~= f.fg or not g or g.kind ~= "refuel_at_base" or g._for_take ~= f.tid then
    if g and g == f.fg and g.kind == "none" then
      M.gpb_end(state, world, info, now, "refuel_cleared")
    else
      M.gpb_end(state, world, info, now, "preempted")
    end
    return
  end
  if (info.shells or 0) >= (f.sh_goal or 40) then
    M.gpb_end(state, world, info, now, "refueled")
    return
  end
  if now - f.start > (C.GPB_REFUEL_TIMEOUT_TICKS or 3000) then
    M.gpb_end(state, world, info, now, "refuel_timeout")
  end
end

-- Each think while a fetch runs (init.lua, before goal validation): the
-- fetch ends on pickup (next pill or done), preemption, timeout, a lost
-- pill, or a blitz on the take's target (checked every
-- GET_PILL_BLOCKERS_BLITZ_CHECK_TICKS with plan_position's own test).
-- A refuel step runs gpb_refuel_tick instead (no blitz check: the take
-- resumes on full shells and plan_position adopts a blitz then).
function M.gpb_tick(state, world, info, now)
  local f = state._gpb
  if f.phase == "refuel" then
    gpb_refuel_tick(state, world, info, now)
    return
  end
  local g = state.goal
  local carried = info.carried_pills or 0
  if carried > f.carried0 then
    f.got = f.got + 1
    f.left = f.left - 1
    M.gpb_log(now, f.tid, f, "picked", info)
    -- C.GPB_TWO_WITH_REFUEL: the 2-pill plan's next step.
    if f.plan_n == 2 and g and (g == f.fg or g.kind == "none") then
      gpb_two_next(state, world, info, now, f, g, carried)
      return
    end
    -- The capture pickup may have left the goal "none" (in place or new).
    if g and (g == f.fg or g.kind == "none")
       and f.left > 0 and carried < (C.PPT_PILL_BLOCKERS_MAX or 2) then
      local nf, why = M.gpb_pick(state, world, info, f.tid, now)
      if nf then
        for k, v in pairs(nf) do f[k] = v end
        f.start, f.carried0 = now, carried
        if g ~= f.fg then
          for k in pairs(g) do
            if not CORE_GOAL_FIELDS[k] then g[k] = nil end
          end
          f.fg = g
        end
        gpb_aim(g, f)
        M.gpb_log(now, f.tid, f, "next", info)
        return
      end
      M.gpb_log(now, f.tid, nil, why, info)
    end
    M.gpb_end(state, world, info, now, "done")
    return
  end
  if g ~= f.fg or g.kind ~= "capture_pill" or g._for_take ~= f.tid then
    M.gpb_end(state, world, info, now, "preempted")
    return
  end
  if now - f.start > (C.GET_PILL_BLOCKERS_TIMEOUT_TICKS or 750) then
    M.gpb_end(state, world, info, now, "timeout")
    return
  end
  local p = world.pills and world.pills[f.pid]
  -- Gone, carried by another tank, or no longer ours.
  if not p or p.in_tank or (p.owner ~= "friendly" and (p.health or 0) > 0) then
    M.gpb_end(state, world, info, now, "lost")
    return
  end
  -- init.lua's capture_pill validation drops a shoot-down of a live pill with
  -- no shells or a dead LGM (the reposition rule); end here first so the
  -- take resumes.
  if (p.health or 0) > 0 then
    if (info.shells or 0) <= 0 then
      M.gpb_end(state, world, info, now, "out_of_shells")
      return
    end
    if info.man_status == C.LGM_DEAD then
      M.gpb_end(state, world, info, now, "lgm_dead")
      return
    end
  end
  if now - f.blitz_tick >= (C.GET_PILL_BLOCKERS_BLITZ_CHECK_TICKS or 25) then
    f.blitz_tick = now
    if M.blitz_adopt_ready(state, f.tid, f.blitz_solo) then
      -- C.GPB_SOLO_BLITZ: only a blitz of 2+ tanks ends the fetch (a member
      -- joined); us alone on it is no blitz.
      local bn = M.gpb_blitz_n(state, info, f.tid, now)
      if not bn or bn > 1 then
        if bn then f.blitz_n = bn end
        -- plan_position adopts the blitz on its first tick (goal._blitz).
        M.gpb_end(state, world, info, now, "blitz")
      end
    end
  end
end

-- init.lua replan hold: true keeps the fetch goal against new_goal. Only
-- survival, an LGM rescue, or a tank / LGM in shooting distance breaks it.
function M.gpb_hold(state, new_goal, cur_mx, cur_my)
  -- C.REPOSITION_DOUBLE: the pair's refuel step is held the same way.
  if not state._gpb and not (state.goal and state.goal._repo_dbl) then return false end
  local k = new_goal.kind
  if k == "flee_to_base" or k == "rescue_lgm" then return false end
  if (k == "attack_tank" or k == "kill_lgm")
     and U.rdist(cur_mx, cur_my, new_goal.mx or 0, new_goal.my or 0)
         <= (C.ATTACK_BASE_PREEMPT_SHOOT_TILES or 8) then
    return false
  end
  return true
end

M.enter_swerve      = enter_swerve

local _EMPTY = {}
-- TILES serving as BLOCKERS in this bot's active pill take, broadcast (pblk) so
-- allies don't reposition / capture / repair a friendly pill sitting on one.
-- Two sources, both read straight off the chosen aim of this take's shield scan
-- (no geometric guessing → the set is stable, changing only when the chosen aim
-- does — no per-tick churn):
--   * actual_blockers of kind "friendly_pill" — a pre-existing friendly pill on
--     the firing line between our standoff and the target (we didn't build it,
--     but the aim uses it as cover).
--   * potential_blockers — empty, buildable, LGM-reachable slots this take
--     intends to BUILD a blocker pill on.
-- We broadcast the TILE (packed my*256+mx), not a pill id, on purpose: a built
-- blocker has no id until it materialises, so a tile lets us declare it at
-- intent time. Each client then flags whatever friendly pill is (or gets built)
-- on a declared tile as _in_use — which also covers the vulnerable partial-
-- health build-up window (a half-built blocker is "damaged" → repair-pool bait).
-- Walls aren't pills, so wall actual_blockers are skipped (nothing to flag).
-- Returns a list of packed tile indices (the shared empty table when not in a take).
function M.current_blocker_tiles(state, world)
  local g = state and state.goal
  -- GET_PILL_BLOCKERS: the own pill a take is fetching (capture_pill with
  -- _for_take, M.gpb_start) is a blocker of that take.
  if g and g._for_take and g.kind == "capture_pill" and g.mx and g.my then
    return { g.my * 256 + g.mx }
  end
  if not g or g.kind ~= "attack_pill" then return _EMPTY end
  local w = g._shield_scan and g._shield_scan.best
  local aim = w and w.best_aim_idx and w.aims and w.aims[w.best_aim_idx] or nil
  if not aim then return _EMPTY end
  local out
  local function add(b)
    if b.mx and b.my then
      out = out or {}
      out[#out + 1] = b.my * 256 + b.mx
    end
  end
  if aim.blockers then
    for _, b in ipairs(aim.blockers) do
      if b.kind == "friendly_pill" then add(b) end
    end
  end
  if aim.potential_blockers then
    for _, b in ipairs(aim.potential_blockers) do add(b) end
  end
  return out or _EMPTY
end

-- PT2_AIM_COOL_BY_BLOCKERS (Andrew, 2026-12-05): the blockers of THIS take
-- that stand now. The take's blocker squares are the chosen aim of its shield
-- scan (aim.blockers: walls and friendly pills already on the firing line;
-- aim.potential_blockers: the squares it builds on; the two lists never share
-- a square). With no chosen aim, the wall build queue (goal._wall_build_list,
-- a copy of potential_blockers) is read instead. A live (health > 0) friendly
-- or allied pill on a square is a pill, else a building / half building is a
-- wall. Reads the existing lists only: no pathfinding, no LOS, no tables.
-- Returns walls, pills, points (AIM_COOL_WALL_POINTS per wall +
-- AIM_COOL_PILL_POINTS per pill).
local function aim_cool_square(world, b)
  if not b or not b.mx or not b.my then return 0, 0 end
  local lst = world and world.pill_at and world.pill_at[b.my * 256 + b.mx]
  for j = 1, lst and #lst or 0 do
    local p = lst[j].pill
    if p and (p.owner == "friendly" or p.owner == "allied")
       and not p.in_tank and not p.carrier and (p.health or 0) > 0 then
      return 0, 1
    end
  end
  local tt = U.ttype(b.mx, b.my)
  if tt == C.T_BUILDING or tt == C.T_HALFBUILD then return 1, 0 end
  return 0, 0
end
local function aim_cool_list(world, list, walls, pills)
  for i = 1, list and #list or 0 do
    local w1, p1 = aim_cool_square(world, list[i])
    walls, pills = walls + w1, pills + p1
  end
  return walls, pills
end
function M.aim_cool_points(goal, world)
  local walls, pills = 0, 0
  local w = goal and goal._shield_scan and goal._shield_scan.best
  local aim = w and w.best_aim_idx and w.aims and w.aims[w.best_aim_idx] or nil
  if aim then
    walls, pills = aim_cool_list(world, aim.blockers, walls, pills)
    walls, pills = aim_cool_list(world, aim.potential_blockers, walls, pills)
  elseif goal then
    walls, pills = aim_cool_list(world, goal._wall_build_list, walls, pills)
  end
  local points = walls * (C.AIM_COOL_WALL_POINTS or 5) + pills * (C.AIM_COOL_PILL_POINTS or 15)
  return walls, pills, points
end

-- PT2_AIM_COOL_BY_BLOCKERS: the aim block's anger cool-down gate, called
-- only while anger > 0.65 would hold. frac = min(1, points / full); the hold
-- goes on while anger > 0.65 + (start - 0.65) * frac, where start = the pill
-- anger when this hold began (goal._aim_cool.start; a hold not seen for over
-- 2 ticks starts again; goal._aim_cool is one table per goal, made on the
-- first hold and reused; the aim block ends a hold with ac.tick = nil). Recomputed every tick, so a lost blocker
-- raises the wait again. AIM_COOL log line when the points change. Returns
-- true to hold.
function M.aim_cool_hold(goal, world, anger, now)
  local ac = goal._aim_cool
  if not ac then
    ac = {}
    goal._aim_cool = ac
  end
  if not ac.tick or now - ac.tick > 2 then
    ac.start, ac.points = anger, nil
  end
  ac.tick = now
  local walls, pills, points = M.aim_cool_points(goal, world)
  local frac = math.min(1, points / math.max(1, C.AIM_COOL_FULL_POINTS or 15))
  local need = 0.65 + (ac.start - 0.65) * frac
  if ac.points ~= points then
    ac.points = points
    print2(string.format("AIM_COOL t=%d walls=%d pills=%d points=%d frac=%.2f need<=%.2f anger=%.2f start=%.2f",
      now, walls, pills, points, frac, need, anger, ac.start))
  end
  return anger > need
end

-- PT2_BLOCKER_MARK (Nov 24, owner's yes: "if a bot is using a built pill as
-- a blocker it needs to communicate that"). The take blocker TILES this bot
-- broadcasts (pblk) and marks _in_use (init.lua), so reposition (ours and
-- the allies') does not shoot a pill a take needs. The union of:
--   * current_blocker_tiles: the attack_pill goal's own scan (v1 or v2);
--   * the chain latch (state._take_blk): the last non-empty current set,
--     kept while the goal is attack_pill / capture_pill on a chain pill (or
--     no goal, for the replan tick) between the kills and captures of the
--     same chain. It ends when every chain pill is ours, carried or gone,
--     when an attack_pill on a pill outside the chain starts, or when any
--     other goal starts (the take was dropped). When no chain pill is still
--     alive (every kill is done) the latch tiles turn soft (see below): the
--     blocker has no job, so it is not "utility" any more, but reposition
--     still leaves it alone until the captures end (arena diag_n t=843).
--     Arena c20 (Nov 24): a hard latch through the capture of the two dead
--     pills kept our placed blocker "utility", so the pill portfolio saw
--     util=2 > reserve=1 and the bot drove off to place the captured pill
--     (beside_sw t=806, +740 ticks);
--   * the pending plan: the best (lowest cost) live pool-6 row in
--     state.cost_cache, when it is priced by a double-take shadow plan
--     (entry._dbl.blk, pt2_dbl.fill_entry: the ally pills on its rays and
--     the squares where it places a pill). This covers the ticks before
--     the take is the goal (gap_w arena, Nov 24: reposition shot the
--     take's ally blocker at brain t=15). A pending tile is a soft mark:
--     it goes out on pblk and stops our reposition (pill._take_pend), but
--     it does not set our own _in_use, so it does not change the pill
--     portfolio roles (arena a3 carry_diag_sw t=351: a pending mark on the
--     ally pill made util=2 and the bot placed its carried pill).
-- false = current_blocker_tiles only. MAST: false.
-- Returns a sorted list of packed tiles (my*256+mx), or the shared empty
-- table, and a set of the tiles that only the pending plan gives (or nil).
local function chain_state(world, ids)
  local open, alive = false, false
  for _, id in pairs(ids) do
    local p = world.pills and world.pills[id]
    if p and not p.in_tank and p.owner ~= "friendly" and p.owner ~= "allied" then
      open = true
      if (p.health or 0) > 0 then alive = true end
    end
  end
  return open, alive
end

function M.take_blocker_tiles(state, world)
  local cur = M.current_blocker_tiles(state, world)
  if not C.PT2_BLOCKER_MARK then
    state._take_blk = nil
    return cur
  end
  local g = state.goal
  local L = state._take_blk
  if g and g.kind == "attack_pill" and g.target_id then
    if #cur > 0 then
      -- Two latches swap (no new tables each think of a take; nothing
      -- outside this function holds them): the spare is cleared and filled,
      -- then made the latch in one store.  A budget kill in the fill leaves
      -- the old latch whole.  A kill between the two stores leaves the
      -- spare the same table as the latch: it is then made new once.
      local S = state._take_blk_spare
      if not S or S == L then S = { ids = {}, set = {} } end
      local ids, set = S.ids, S.set
      for k in pairs(ids) do ids[k] = nil end
      for k in pairs(set) do set[k] = nil end
      local chain = g._pt2 and g._pt2.ids
      if chain then for k, id in pairs(chain) do ids[k] = id end end
      ids[#ids + 1] = g.target_id
      for _, id in pairs(ids) do set[id] = true end
      S.tiles = cur
      state._take_blk = S
      state._take_blk_spare = L
      L = S
    elseif L and not L.set[g.target_id] then
      L = nil
      state._take_blk = nil
    end
  end
  local hard = L   -- latch tiles that still set _in_use
  if L then
    local open, alive = chain_state(world, L.ids)
    local idle = not g or g.kind == "none"
    local on_chain = g and (g.kind == "attack_pill" or g.kind == "capture_pill")
      and g.target_id and L.set[g.target_id]
    if not open or not (idle or on_chain) then
      L = nil
      state._take_blk = nil
    end
    hard = L and alive and L or nil
  end
  local pend
  -- The lowest cost; a tie goes to the lower key, so the pick does not
  -- depend on the table's walk order.
  local best, bcost, bkey = nil, 1e29, nil
  for k, ce in pairs(state.cost_cache or _EMPTY) do
    if ce._p == 6 and not ce._reject and ce.cost
       and (ce.cost < bcost or (ce.cost == bcost and best and tostring(k) < bkey)) then
      best, bcost, bkey = ce, ce.cost, tostring(k)
    end
  end
  if best and best._dbl and not best._dbl.skip then pend = best._dbl.blk end
  if not L and not pend then return cur end
  local seen, out = {}, {}
  local function add(list)
    if not list then return end
    for _, ti in ipairs(list) do
      if not seen[ti] then seen[ti] = true; out[#out + 1] = ti end
    end
  end
  add(cur); add(hard and hard.tiles)
  local soft
  local function add_soft(list)
    if not list then return end
    for _, ti in ipairs(list) do
      if not seen[ti] then soft = soft or {}; soft[ti] = true end
    end
    add(list)
  end
  add_soft(L and L.tiles); add_soft(pend)
  if #out == 0 then return _EMPTY end
  table.sort(out)
  return out, soft
end

-- Shield WALL tiles this take is BUILDING, broadcast (bwl) ONLY while in
-- build_walls so blitz soldiers route their shot AROUND them — a freshly built
-- friendly wall blocks a soldier's shell exactly like an enemy one, and the wall
-- isn't in the soldier's world map until it materialises. Distinct from
-- current_blocker_tiles (pblk): that's the friendly-PILL repair-protection set;
-- this is the WALL set (potential_blocker slots being laid + any non-pill, i.e.
-- wall, actual blockers used as cover). Gated to build_walls because an early-
-- joiner take aborts the shield (BLITZ_ABORT_BUILD_ON_READY) and builds nothing.
-- Returns packed tile indices (my*256+mx), or the shared empty table.
function M.current_shield_wall_tiles(state, world)
  local g = state and state.goal
  if not g or g.kind ~= "attack_pill" or g.substate ~= "build_walls" then return _EMPTY end
  local w = g._shield_scan and g._shield_scan.best
  local aim = w and w.best_aim_idx and w.aims and w.aims[w.best_aim_idx] or nil
  if not aim then return _EMPTY end
  local out
  local function add(b)
    if b.mx and b.my then out = out or {}; out[#out + 1] = b.my * 256 + b.mx end
  end
  if aim.potential_blockers then for _, b in ipairs(aim.potential_blockers) do add(b) end end
  if aim.blockers then for _, b in ipairs(aim.blockers) do if b.kind ~= "friendly_pill" then add(b) end end end
  return out or _EMPTY
end

-- Skip the swerve/curve-away when we can simply TANK the rest of the kill:
-- while the pill is still alive and pill.health * SWERVE_SKIP_ARMOUR_PER_HP
-- <= our armour, we can absorb finishing it, so buck in and keep firing
-- instead of peeling off (which costs shots/time). Only true for a live pill —
-- once it's dead the normal swerve still runs to exit/capture.
local function can_tank_finish(pill, info)
  -- Tank the finish ONLY when ALL hold: pill nearly dead (HP <= 3), pill
  -- currently calm (anger <= 0.34 this instant), AND armour is sufficient to
  -- soak it (hp * per_hp <= armour). Otherwise swerve as usual.
  local hp = pill and (pill.health or 0) or 0
  if hp <= 0 then return false end
  local anger = pill and (pill.anger or 0) or 0
  return hp <= (C.TANK_FINISH_MAX_HP or 3)
     and anger <= (C.TANK_FINISH_MAX_ANGER or 0.34)
     and hp * (C.SWERVE_SKIP_ARMOUR_PER_HP or 5) <= (info.armour or 0)
end
M.can_tank_finish = can_tank_finish

-- One-time COMMIT decision (made at build_walls / charge, or lazily at first
-- fire): when this pill is down to its last HP, will we SOAK the finish (skip
-- the swerve and eat the last shots) or always peel off? Decided ONCE and
-- stored on the goal so the firing substates don't re-decide every tick.
-- Soak only if armour can cover finishing a pill AND the firing spot isn't in
-- heavy pill crossfire AND no enemy tank can hit us — the old per-tick check
-- looked only at the target pill, so a tank could soak into a defended cluster
-- (crossfire / enemy tank) and die. print2-logged at the moment of decision.
local function commit_soak_finish(goal, state, info)
  if goal._soak_finish ~= nil then return goal._soak_finish end
  local per_hp  = C.SWERVE_SKIP_ARMOUR_PER_HP or 5
  local need    = (C.TANK_FINISH_MAX_HP or 3) * per_hp
  local fx      = goal.standoff_mx or (bit.rshift(info.tankx, 8))
  local fy      = goal.standoff_my or (bit.rshift(info.tanky, 8))
  local pdang   = threat.pill_at(fx, fy) or 0
  local n_tanks = (state.perc and state.perc.enemy_tanks) and #state.perc.enemy_tanks or 0
  local armour  = info.armour or 0
  local ok, why
  if armour < need then ok, why = false, "armour_low"
  elseif pdang >= (C.TANK_COMBAT_DEFENDED_DANGER or 30) then ok, why = false, "crossfire"
  elseif n_tanks > 0 then ok, why = false, "enemy_tank"
  else ok, why = true, "ok" end
  goal._soak_finish = ok
  print2(string.format("SOAK_DECIDE t=%d %s (%s) arm=%d need=%d xfire@(%d,%d)=%.0f tanks=%d sub=%s",
    state.tick or 0, ok and "SOAK" or "SWERVE", why, armour, need, fx, fy, pdang, n_tanks, tostring(goal.substate)))
  return ok
end
M.commit_soak_finish = commit_soak_finish

-- Returns a non-nil reason string when current armour vs pill HP make
-- pressing on with the take unsafe.  Used at the start of approach /
-- build_walls / charge to abort attack_pill early instead of dying
-- mid-charge.  The reason text feeds clear_attack_goal so the left-top
-- "last attack cleared" overlay shows WHY we bailed.
local function armour_unsafe_for_pill_take(info, pill_hp, blitz_2plus, goal)
  -- On a true blitz with >= 2 tanks the ally shares the incoming fire, so don't
  -- abort the take on low armour — even armour 0 presses on, the partner helps.
  if blitz_2plus then return nil end
  -- CHARGE NOW IGNORES SAFETY: a person said go in; armour is not a reason
  -- to stop (C.CHARGE_NOW_IGNORE_SAFETY).
  if goal and goal._charge_now and C.CHARGE_NOW_IGNORE_SAFETY then return nil end
  -- A FORCED scenario order (M.order_forced): armour is not a reason to
  -- drop the take either, or the bot picks it, drops it and picks it again.
  if goal and (goal._order_forced or goal._order_person) then return nil end
  if not pill_hp or pill_hp < C.ATTACK_PILL_UNSAFE_HP_THRESHOLD then return nil end
  local arm = info and info.armour or 0
  if arm >= C.ATTACK_PILL_UNSAFE_ARMOUR_FLOOR then return nil end
  return string.format("armour_too_low: arm=%d (need >= %d) vs pillHP=%d (>= %d)",
                       arm, C.ATTACK_PILL_UNSAFE_ARMOUR_FLOOR,
                       pill_hp, C.ATTACK_PILL_UNSAFE_HP_THRESHOLD)
end
M.armour_unsafe_for_pill_take = armour_unsafe_for_pill_take

-- True while this bot holds a FORCED attack_pill order on this goal's pill:
-- a scenario hint with `force` (orders.lua, C.ORDER_HINT_FORCE).  The order
-- row is injected every think while it is held, so an abort for a preference
-- only drops the goal for the order to pick it again a few ticks later.
function M.order_forced(state, goal)
  local o = state and state._order
  return (o ~= nil and o.force and o.kind == "attack_pill" and goal ~= nil
          and goal.target_id ~= nil and o.tid == goal.target_id) and true or false
end

-- True when our take's target pill is an ally's ACTIVE blitz call and we haven't
-- been accepted into that blitz (and we don't command it). Gates plan_position ->
-- approach: hold and negotiate a coordinated standoff FIRST, instead of barreling
-- onto the pill uninvited as a rogue solo attacker (which is how multiple tanks
-- end up piling on one blitz pill). Resolves the moment the commander accepts us
-- (squad_blitz_accepted -> approach) or its call closes / we're rejected (re-plan).
local function blitz_join_unaccepted(state, info)
  local g = state.goal
  if not (g and g.target_id and g.target_id >= 0 and state.blitz_calls) then return false end
  if state.squad_role == "c" then return false end       -- we command this take
  if state.squad_blitz_accepted then return false end     -- already an accepted soldier
  local self_pn = info and info.player_number
  for cmdr, call in pairs(state.blitz_calls) do
    if cmdr ~= self_pn and call.pill == g.target_id then return true end
  end
  return false
end
M.blitz_join_unaccepted = blitz_join_unaccepted

-- STILL_POS_TOL: max world-unit drift over the still-window that
-- still counts as "stopped". Without this, a 1-wu-per-tick jitter
-- (common on tree/swamp tiles where info.speed lies about actual
-- ground motion) keeps resetting `since` and effectively_stopped
-- never returns true even when the tank is visually frozen.
-- 4 wu = ¼ game-pixel — well below anything that matters for aim.
local STILL_POS_TOL = 4
local function effectively_stopped(state, info, now, speed_tol, still_ticks, key)
  if info.speed <= speed_tol then return true end
  state.attack_motion = state.attack_motion or {}
  local sub = state.attack_motion[key] or {}
  state.attack_motion[key] = sub
  -- Anchor on first call OR when drift exceeds tolerance.
  if not sub.wx then
    sub.wx, sub.wy, sub.since = info.tankx, info.tanky, now
    return false
  end
  local dx = info.tankx - sub.wx
  local dy = info.tanky - sub.wy
  if dx * dx + dy * dy > STILL_POS_TOL * STILL_POS_TOL then
    sub.wx, sub.wy, sub.since = info.tankx, info.tanky, now
    return false
  end
  return (now - sub.since) >= still_ticks
end

-- Attack pill constants (from constants.lua)
-- ATTACK_PILL_STANDOFF: distance to stand from pill
-- ATTACK_PILL_RANGE: max distance to start shooting
-- ATTACK_CURVE_AFTER_HITS: hits before curving away
-- ATTACK_CURVE_TICKS: duration of curve-away maneuver

-- Find a pill at (mx, my) via spatial index. Returns the pill entry or nil.
-- Emit the candidate-spot overlay (LOS box, danger box, maneuver
-- ellipse, maneuver tiles, score label) for a list of spots around a
-- pill. Mirrors the inline draw block at the bottom of
-- update_attack_substate so the same visual style is used for both
-- the goal pill (where show_all gates non-chosen) and the per-pill
-- emission from the pool-6 evaluator (where every spot draws).
-- viz_id picks which V-dialog row gates the emission.
-- mode (optional): "all" | "bucket" | "winner". Default "all" draws
-- every spot. "bucket" filters to s.in_bucket; "winner" filters to
-- s.deg == chosen_deg.
-- alpha_scale (optional, default 1.0): multiplier on every alpha so
-- the goal-pill emission can render bolder than the pool-6 candidates
-- without duplicating the renderer.
function M.draw_pill_eval_spots(spots, pmx, pmy, viz_id, mode, chosen_deg, alpha_scale)
  if not spots then return end
  if not viz.is_on(viz_id) then return end
  mode = mode or "all"
  alpha_scale = alpha_scale or 1.0
  local safe_r = C.ATTACK_SAFE_RADIUS
  local n_detail = 0   -- clickable D-detail entries recorded this call (for the print2 marker)
  local function a(v)
    local x = math.floor(v * alpha_scale + 0.5)
    if x > 255 then x = 255 elseif x < 0 then x = 0 end
    return x
  end
  for _, s in ipairs(spots) do
    if s.cx
       and (mode ~= "bucket" or s.in_bucket)
       and (mode ~= "winner" or s.deg == chosen_deg) then
      -- Inner box: green=LOS, red=no LOS
      local cr, cg = s.has_los and 0 or 200, s.has_los and 200 or 0
      viz.rect(viz_id, s.cx - 0.15, s.cy - 0.15,
                       s.cx + 0.15, s.cy + 0.15, cr, cg, 0, a(200))
      if s.has_los then
        local sr, sg = (s.total_score or 999) < 10 and 0 or 255,
                       (s.total_score or 999) < 10 and 200 or 165
        viz.rect(viz_id, s.cx - 0.25, s.cy - 0.25,
                         s.cx + 0.25, s.cy + 0.25, sr, sg, 0, a(120))
        if s.maneuver_tiles then
          for _, t in ipairs(s.maneuver_tiles) do
            viz.rect(viz_id, t.x, t.y, t.x + 1, t.y + 1, 255, 255, 0, a(80))
          end
        end
        -- Maneuver ellipse outline. Radii match score_attack_spot
        -- (r_long = ATTACK_SAFE_RADIUS, r_short = that / 3) so the
        -- drawn shape tracks the actual scoring geometry.
        do
          local edx = pmx + 0.5 - s.cx
          local edy = pmy + 0.5 - s.cy
          local elen = math.sqrt(edx * edx + edy * edy)
          if elen < 0.01 then edx, edy, elen = 0, -1, 1 end
          local ux, uy = edx / elen, edy / elen
          local vx, vy = -uy, ux
          local rl, rs = safe_r, safe_r / 3.0
          local segs = 24
          local px, py
          for i = 0, segs do
            local ang = (i / segs) * 2 * math.pi
            local eu = math.cos(ang) * rl
            local ev = math.sin(ang) * rs
            local nx = s.cx + eu * ux + ev * vx
            local ny = s.cy + eu * uy + ev * vy
            if px then
              local er, eg = (s.total_score or 999) < 10 and 0 or 255,
                             (s.total_score or 999) < 10 and 200 or 165
              viz.line(viz_id, px, py, nx, ny, er, eg, 0, a(80))
            end
            px, py = nx, ny
          end
        end
        -- Score label. Pink for everyone; bucket members get a dark
        -- purple overdraw on top so the contenders stand out from the
        -- losers at a glance.
        if (s.total_score or 999) < 900 then
          local label = string.format("A%.0f+B%.0f+D%.0f+E%.0f=%.0f",
            s.score_a or 0, s.score_b or 0, s.score_d or 0,
            s.score_e or 0, s.total_score or 0)
          viz.text(viz_id, s.cx - 1, s.cy - 0.5, label,
                   "topleft", 255, 0, 255, a(200))
          if s.in_bucket then
            viz.text(viz_id, s.cx - 1, s.cy - 0.5, label,
                     "topleft", 60, 0, 100, 255)
            local dij_label = string.format("dij=%.0f", s._dij or 0)
            viz.text(viz_id, s.cx - 1, s.cy - 0.1, dij_label,
                     "topleft", 60, 0, 100, 255, 0.6)
          end
        end
        -- D-detail: each clear-LOS candidate becomes clickable in the inspector
        -- with its full score breakdown, so you can see WHY one spot beat another
        -- (lower total_score wins; ties broken in the bucket). The winner is the
        -- chosen_deg spot. No-LOS spots are omitted (already shown as red boxes).
        if viz.detail_live then
          local is_win = chosen_deg and s.deg == chosen_deg
          local did = string.format("%s_%d_%d", viz_id, s.mx or 0, s.my or 0)
          viz.detail_rect(did, s.cx - 0.3, s.cy - 0.3, s.cx + 0.3, s.cy + 0.3,
            string.format("spot (%d,%d) deg=%.0f total=%.0f%s",
              s.mx or 0, s.my or 0, s.deg or -1, s.total_score or -1,
              is_win and "  <WINNER>" or ""))
          viz.detail_text(did, string.format("total_score = %.0f  (LOWER is better)", s.total_score or -1))
          viz.detail_text(did, string.format("  A danger    = %.0f", s.score_a or 0))
          viz.detail_text(did, string.format("  B hotspot   = %.0f", s.score_b or 0))
          viz.detail_text(did, string.format("  D terrain   = %.0f", s.score_d or 0))
          viz.detail_text(did, string.format("  E crossfire = %.0f", s.score_e or 0))
          viz.detail_text(did, string.format("dij_travel=%.0f  bucket=%s  LOS=clear",
            s._dij or 0, tostring(s.in_bucket or false)))
          -- The human-decoy costs (C.HUMAN_DECOY_AWARE), when they touched
          -- this spot: how adj_score and the travel rank were built.
          if s._hd_cost then
            viz.detail_text(did, "human decoy: " .. M.human_decoy_txt(s._hd_cost, s._hd_space,
              s._hd_behind, s._hd_dsh, s._hd_dsp, s._hd_dhp))
            viz.detail_text(did, string.format("  adj_score = total %.1f + infl %d + hd %.1f = %.1f  (green < 10)",
              s.total_score or 0, s._infl_adj or 0, s._hd_cost, s._adj_score or 0))
            if s._hd_dij then
              viz.detail_text(did, string.format("  rank = dij %.1f + hd %.1f = %.1f  (lowest green wins)",
                s._hd_dij, s._hd_cost, s._est or 0))
            end
          end
          if is_win then viz.detail_text(did, "WINNER: lowest total_score among clear-LOS, non-rejected spots") end
          n_detail = n_detail + 1
        end
      end
    end
  end
  -- Marker so you can grep which ticks/bots recorded clickable spot details
  -- (the per-bot log + ===TICK=== context give the tick & bot). Only fires when
  -- the layer is on and at least one candidate was recorded.
  if n_detail > 0 then print2(string.format("DETAIL_REC viz=%s pill=(%d,%d) candidates=%d/%d", viz_id, pmx or -1, pmy or -1, n_detail, #spots)) end
end

function M.find_pill_at(world, mx, my)
  local entries = world.pill_at[my * 256 + mx]
  if not entries then return nil end
  return entries[1] and entries[1].pill or nil
end

-- =========================================================================
-- Pill attack position planner
-- =========================================================================

-- Check every intermediate tile between (x0,y0) and (x1,y1) is water.
-- When true a boat shell travels over them and strikes the first land (the pill).
local water_corridor_to = U.water_corridor_to

-- Simulate the tank shot from the chosen standoff to the target pill and
-- return a reason string if the path is blocked, or nil if it is clear.
-- Blocking conditions:
--   * any pill (friendly or enemy) other than the target on the path
--   * more than one wall tile on the outgoing path
-- Walls are allowed up to a count of 1 (one shield wall sitting on the
-- path edge is acceptable; two means something went badly wrong with the
-- setup).  Called every tick in the pre-fire substates so a newly-placed
-- strategic pill that landed in the corridor triggers an immediate replan.
local function standoff_shot_obstacle(goal, pill, world)
  if not (goal.standoff_fx and goal.standoff_fy) then return nil end
  local pmx, pmy = pill.mx, pill.my
  -- Aim: the point on the pill the planner proved we can actually hit from this
  -- spot (goal.aim_wx/aim_wy — centre or a corner, set by plan_position's
  -- clear-aim gate and by the shield scan), then the winning PPT corner, then
  -- the pill centre. Testing the CENTRE line on a take that is deliberately
  -- aiming at a corner is what made this check ban perfectly good spots.
  local target_wx, target_wy
  if goal.aim_wx and goal.aim_wy then
    target_wx, target_wy = goal.aim_wx, goal.aim_wy
  elseif goal._shield_scan and goal._shield_scan.best then
    local w   = goal._shield_scan.best
    local off = shield.fire_aim(w.best_aim_idx or 1)
    target_wx = (bit.lshift(pmx, 8)) + math.floor(off[1] * 256)
    target_wy = (bit.lshift(pmy, 8)) + math.floor(off[2] * 256)
  else
    target_wx = bit.bor((bit.lshift(pmx, 8)), 128)
    target_wy = bit.bor((bit.lshift(pmy, 8)), 128)
  end
  local spot_wx  = math.floor(goal.standoff_fx * 256 + 0.5)
  local spot_wy  = math.floor(goal.standoff_fy * 256 + 0.5)
  local origin_mx = bit.rshift(spot_wx, 8)
  local origin_my = bit.rshift(spot_wy, 8)
  local tiles = cpf.simulate_shot(spot_wx, spot_wy,
                                  target_wx, target_wy,
                                  cpf.SHOT_TANK, 0)
  if not tiles then return nil end
  local wall_n = 0
  for _, t in ipairs(tiles) do
    if t.mx == pmx and t.my == pmy then break end  -- reached target pill tile
    if t.mx ~= origin_mx or t.my ~= origin_my then
      -- Pill in path (other than target)?
      local plist = world.pill_at and world.pill_at[t.my * 256 + t.mx]
      if plist then
        for _, e in ipairs(plist) do
          -- SHOT_PATH_SKIP_DEAD_PILLS: a dead pill lets the shell pass
          if U.pill_entry_stops_shell(world, e, t.mx, t.my) then
            return string.format("pill at (%d,%d) in shot path", t.mx, t.my)
          end
        end
      end
      -- A pill our man (or an ally's) is walking to build here: it will be a
      -- blocker in a few seconds, so treat it as one now (knob-gated fill,
      -- see spot_margin.pending_pill_at).
      if SM.pending_pill_at(world, t.mx, t.my) then
        return string.format("pending pill at (%d,%d) in shot path", t.mx, t.my)
      end
      -- Wall count gate.
      local tt = U.ttype(t.mx, t.my)
      if tt == C.T_BUILDING or tt == C.T_HALFBUILD then
        wall_n = wall_n + 1
        -- A wall-pass take (goal.through_walls, C.ATTACK_PILL_WALL_FALLBACK)
        -- chose this line knowing the walls are on it: it shoots through them.
        if wall_n > 1 and not goal.through_walls then
          return string.format("2+ walls in shot path (at (%d,%d))", t.mx, t.my)
        end
      end
    end
  end
  return nil
end

-- Shot-path obstacle check: simulate a shell from the tank's current
-- position toward the aim point. Count how many shots it would take to
-- clear all obstacles (forest, walls) before the shell reaches the
-- target pill tile. Returns (shots_needed, reason_str) where
-- shots_needed is the extra shots to clear the path (0 = clear path),
-- or (math.huge, reason) if an impassable obstacle (other pillbox) blocks.
--
-- Optional quiet (8th arg): no SHOT_REACH_DBG line when the shell misses the
-- pill. The finetune lane sampler (M.finetune_lane_target) tests many angles
-- that miss on purpose.
--
-- Optional clear (9th arg, C.SHOOT_PILL_ABORT_FIX): square index -> hits our
-- shells in flight will put on that tree / wall (update_shot_accounting's
-- goal._clear_hits). A square costs only the shots it still needs after
-- those hits. The 4th return is the count without that credit (the old rule).
local function shot_path_obstacle_count(info, goal, world, aim_wx, aim_wy, from_wx, from_wy, quiet, clear)
  local pmx, pmy = goal.mx, goal.my
  -- Fire the tank's LIVE float gun angle (info.tank_angle, straight from the
  -- engine's MY_TANK->angle) — bit-exact with the shot the engine will actually
  -- fire. This is the fire-time twin of standoff_shot_obstacle: that one SCORES
  -- hypothetical standoff tiles (no live tank → it must infer the angle from
  -- spot->pill, brad-quantized), but here the tank is parked and aimed, so
  -- inferring/quantizing an angle to the aim-point diverged from the real shot
  -- and false-aborted takes that actually land. Use the known heading instead.
  --
  -- Optional aim override (aim_wx/aim_wy, world coords): for a caller that must
  -- test a line the gun is not pointing down YET. The blitz GO gate asks "if we
  -- charge from here, aiming at the pill CENTRE the way steering's charge does,
  -- is anything solid in the way?" while the gun is still settling inside
  -- SQUAD_BLITZ_AIM_TOL. Pass nothing and the behaviour is exactly as before.
  --
  -- Optional origin override (from_wx/from_wy, world units, only together with
  -- an aim override): fire the test shell from a point other than the tank.
  -- The blitz GO gate passes the soldier's planned standoff here
  -- (C.BLITZ_GO_GATE_FROM_STANDOFF): the soldier waits at its SETUP point,
  -- 2.25 tiles behind the standoff, and the charge fires from the standoff.
  local ox, oy = info.tankx, info.tanky
  if from_wx and from_wy and aim_wx and aim_wy then ox, oy = from_wx, from_wy end
  local tiles
  if aim_wx and aim_wy then
    tiles = cpf.simulate_shot(ox, oy, aim_wx, aim_wy,
                              cpf.SHOT_TANK, 0)
  else
    tiles = cpf.simulate_shot_angle(info.tankx, info.tanky,
                                    info.tank_angle or 0,
                                    cpf.SHOT_TANK, 0)
  end
  if not tiles then return 0, "no sim" end
  local origin_mx = bit.rshift(ox, 8)
  local origin_my = bit.rshift(oy, 8)
  -- C.SHOT_CHECK_SPAWN_SQUARE (shot_lane.lua): test from the spawn square on;
  -- skip the tank's square only when it is not the spawn square. Off: skip
  -- the tank's square wherever it comes, as before.
  local first_test = nil
  if C.SHOT_CHECK_SPAWN_SQUARE then
    local ang
    if aim_wx and aim_wy then
      ang = U.aim_at_f(ox / 256.0, oy / 256.0, aim_wx / 256.0, aim_wy / 256.0)
    else
      ang = info.tank_angle or 0
    end
    local smx, smy = SL.spawn_sq(ox, oy, ang)
    first_test = SL.first_tested(tiles, smx, smy)
  end
  local shots, raw_shots = 0, 0
  local reached_pill = false
  local prev_mx, prev_my = nil, nil
  for ti, t in ipairs(tiles) do
    -- Exact hit on the pill tile…
    if t.mx == pmx and t.my == pmy then
      reached_pill = true
      break
    end
    -- …OR a diagonal corner-skip: a dead-on diagonal shot passes through the
    -- CORNER of the pill tile, and the discretized walk records the two
    -- flanking tiles but not the pill tile itself (so the exact test above
    -- misses even though the shell visibly crosses the pill). When the step
    -- from the previous tile to this one is diagonal, the shell also crossed
    -- the two corner tiles (prev_mx,t.my) and (t.mx,prev_my) — accept the
    -- pill if it's one of them.
    if prev_mx and t.mx ~= prev_mx and t.my ~= prev_my then
      if (pmx == prev_mx and pmy == t.my)
         or (pmx == t.mx and pmy == prev_my) then
        reached_pill = true
        break
      end
    end
    prev_mx, prev_my = t.mx, t.my
    local tested
    if first_test then tested = ti >= first_test
    else tested = (t.mx ~= origin_mx or t.my ~= origin_my) end
    if tested then
      local tt = U.ttype(t.mx, t.my)
      local cost = (tt == C.T_BUILDING and 5)      -- 1 hit → halfbuild + 4 life
                or (tt == C.T_HALFBUILD and 4)     -- worst case: life=4
                or (tt == C.T_FOREST and 1) or 0
      if cost > 0 then
        raw_shots = raw_shots + cost
        local inbound = clear and clear[t.my * 256 + t.mx] or 0
        if inbound < cost then shots = shots + (cost - inbound) end
      else
        local plist = world.pill_at and world.pill_at[t.my * 256 + t.mx]
        if plist then
          for _, e in ipairs(plist) do
            -- Validate against the LIVE pill table, not the cached index entry:
            -- world.pills[id] is the source of truth, and a pill_at entry can go
            -- stale (point to an old table) when a pill is captured/carried/replaced
            -- — that's how a pill an ally has DRIVEN OVER (now in_tank, hp 0) was
            -- still blocking shots as a phantom hp-15 obstacle. Only a genuinely
            -- DEPLOYED, alive pill ACTUALLY on this tile blocks the shell.
            local p = e.id and world.pills[e.id]
            if p and not p.in_tank and (p.health or 0) > 0
               and p.mx == t.mx and p.my == t.my then
              return math.huge, string.format("pill at (%d,%d) hp=%d", t.mx, t.my, p.health)
            end
          end
        end
      end
    end
  end
  if not reached_pill and not quiet then
    local lastt = tiles[#tiles]
    print2(string.format("SHOT_REACH_DBG reached=false pill=(%d,%d) angle=%.1f tank=(%d,%d) ntiles=%d last=(%s,%s)",
      pmx, pmy, info.tank_angle or -1, bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8),
      #tiles, lastt and tostring(lastt.mx) or "?", lastt and tostring(lastt.my) or "?"))
  end
  return shots, nil, reached_pill, raw_shots
end
M._shot_path_obstacle_count = shot_path_obstacle_count   -- unit tests

-- CLEAR_TURN_TAP_PROGRESS: the clear lane around the gun from where the tank
-- stands now. An angle is clear when its shell (same sim and gun range as the
-- finetune on_pill test) crosses the pill square and shot_path_obstacle_count
-- finds no live pill before it. The lane is sampled once per tank position on
-- a grid around the gun angle (aim_lane.lua) and kept in goal._ft_lane; a new
-- sample is taken when the tank moves, the pill changes or the gun leaves the
-- middle half of the window. Returns (nearest clear angle, abs error in brad)
-- or nil when no sampled angle is clear.
function M.finetune_lane_target(info, goal, world, angle_f)
  local AL = require("aim_lane")
  local lane = goal._ft_lane
  if not lane or lane.x ~= info.tankx or lane.y ~= info.tanky
     or lane.pmx ~= goal.mx or lane.pmy ~= goal.my
     or math.abs(AL.adiff(lane.base, angle_f)) > lane.n * lane.step / 2 then
    local pmx, pmy = goal.mx, goal.my
    local probe = setmetatable({}, { __index = info })
    lane = AL.scan(function(a)
      local path = cpf.simulate_shot_angle(info.tankx, info.tanky, a,
                                           cpf.SHOT_TANK, info.gunrange or 14)
      local on = false
      if path then
        for _, t in ipairs(path) do
          if t.mx == pmx and t.my == pmy then on = true; break end
        end
      end
      if not on then return false end
      probe.tank_angle = a
      return shot_path_obstacle_count(probe, goal, world, nil, nil, nil, nil, true) ~= math.huge
    end, angle_f)
    lane.x, lane.y, lane.pmx, lane.pmy = info.tankx, info.tanky, pmx, pmy
    goal._ft_lane = lane
  end
  return AL.nearest(lane, angle_f)
end

-- Ban the approach angle we are CURRENTLY using on this pill (the 5° bucket of
-- goal._chosen_deg plus its two neighbours) so the next plan_position sweep has
-- to pick a different line, and drop the caches that would otherwise hand the
-- same angle straight back. Returns the banned centre bucket, or nil if we have
-- no chosen angle to ban.
--
-- Factored out of the per-tick standoff sanity check (SANITY_BAN) because the
-- blitz GO gate needs exactly the same thing: both discover mid-take that the
-- line we picked is blocked by something that will NOT move (one of our own
-- pills), so replanning on the same angle would just loop.
--
-- ban_pill_angle is the same ban for any angle deg (v2's ring bearing, as
-- goal._chosen_deg) on the pill at (pmx, pmy), pid = its world.pills id (its
-- sweep cache is dropped). M.ban_pill_angle exports it: the double-take
-- standoff check (PT2_DBL_STANDOFF_CLEAR_SHOT, pt2_dbl.so_check) bans the
-- angle of a chain standoff with no clear shot.
local function ban_pill_angle(state, pmx, pmy, deg, pid, now, ttl)
  if not (state and deg) then return nil end
  ttl = ttl or 9000                              -- ~3 min @ 50 Hz
  local pkey = pmy * 256 + pmx
  state.banned_pill_angles = state.banned_pill_angles or {}
  local pill_bans = state.banned_pill_angles[pkey]
  if not pill_bans then
    pill_bans = {}
    state.banned_pill_angles[pkey] = pill_bans
  end
  local bucket = math.floor((deg % 360) / 5) * 5
  for _, off in ipairs({ -5, 0, 5 }) do
    pill_bans[(bucket + off) % 360] = now + ttl
  end
  -- The ban is honoured by the angle SWEEP, but plan_position reuses this
  -- pill's cached sweep (state._pill_eval_cache, TTL 250) and the pool's spot
  -- cache -- both computed before the ban -- so the same angle came straight
  -- back (g9fix bot3 t=29069..29177: 90..100 deg re-picked three times inside
  -- one ban). Drop both caches so the next plan_position sweeps afresh with the
  -- ban in force.
  if pid ~= nil then
    if state._pill_eval_cache    then state._pill_eval_cache[pid]    = nil end
    if state._pill_eval_progress then state._pill_eval_progress[pid] = nil end
  end
  if state._pill_diff_cache then
    state._pill_diff_cache[pmx .. ":" .. pmy .. ":" .. (state.phase or "")] = nil
  end
  -- The SHIELD scan is cached too, keyed partly on the standoff we are about to
  -- move off. If the sweep happens to hand back the same standoff tile the key
  -- matches and a scan computed BEFORE this ban -- whose nudged candidate ring
  -- still contains the banned bucket -- would be reused wholesale. Drop it so
  -- the next plan_position rescans with the ban in force.
  state._shield_scan_cache = nil
  return bucket
end
M.ban_pill_angle = ban_pill_angle

local function ban_current_pill_angle(state, goal, pmx, pmy, now, ttl)
  if not (state and goal and goal._chosen_deg) then return nil end
  return ban_pill_angle(state, pmx, pmy, goal._chosen_deg, goal.target_id, now, ttl)
end

-- Count forest tiles on the Bresenham line from (x0,y0) to (x1,y1), excluding
-- endpoints.  Each one would be destroyed by a shell fired along this path —
-- a resource cost since the brain farms trees for road building and pill repair.
-- Counts forest tiles on the line from (x0,y0) to (x1,y1).
-- If `do_viz` is true, draws a white outline on each forest tile considered.
local function forest_tiles_on_path(x0, y0, x1, y1, do_viz)
  local count = 0
  -- Use precise sub-pixel walk: tile centers at +0.5
  U.line_walk(x0 + 0.5, y0 + 0.5, x1 + 0.5, y1 + 0.5, function(cx, cy)
    if U.ttype(cx, cy) == C.T_FOREST then
      count = count + 1
      if do_viz then
        viz.rect("forest_path_tiles", cx,        cy,        cx + 1,    cy + 1,    255, 255, 255, 220)
        viz.rect("forest_path_tiles", cx + 0.05, cy + 0.05, cx + 0.95, cy + 0.95, 255, 255, 255, 220)
      end
    end
  end)
  return count
end

-- Score a single candidate standoff tile (cx, cy) for attacking `pill`.
-- Returns a score (lower is better) or math.huge if the position is unusable.
-- When orbit_radius is non-nil, also penalizes slow/hazardous terrain on the
-- orbit arc (for circle-strafe attacks like bpc).
-- Clear SHOT from a standoff tile to the pill, using the C shell SIMULATION
-- (cpf.simulate_shot — same physics as the engine, the authoritative "what tiles
-- does this shell actually cover" answer) rather than a naive grid line. The shot
-- is clear iff the simulated trajectory REACHES the pill tile; if it stops short
-- on a wall, a base that stops it, or another pillbox, the shell hits that instead — a
-- take from such a standoff would just shell the obstacle (e.g. an enemy base
-- between us and the pill). Endpoints excluded. Shared by score_standoff AND
-- pick_standoff's fallback so EVERY chosen standoff is verified to have a real
-- shot at the pill.
-- Returns true, or false plus what stopped the shell first ("base", "wall",
-- "pill" or "short" = the shell never reached the pill) and that square
-- (mx, my; nil for "short"). M.standoff_clear_shot exports it for the
-- double-take standoff check (PT2_DBL_STANDOFF_CLEAR_SHOT, pt2_dbl.so_check).
-- aox, aoy: the aim point inside the pill square (world units 0..255);
-- nil = the pill's centre (128, 128), as before.
-- The walk over the shell's squares (tiles) from square (cx, cy), shared by
-- standoff_clear_shot and M.dbl_shot_check's whole-step shots.
local function shot_tiles_clear(world, tiles, cx, cy, pill)
  for _, t in ipairs(tiles) do
    if t.mx == pill.mx and t.my == pill.my then
      return true  -- shell trajectory reaches the target pill → clear shot
    end
    if not (t.mx == cx and t.my == cy) then  -- skip our own (origin) tile
      -- A base stops the shell before it reaches the pill only under the
      -- engine rule (U.base_stops_tank_shell): from land, our own, allied
      -- and neutral bases do not.
      if U.base_tile_stops_tank_shell(world, t.mx, t.my, cx, cy) then return false, "base", t.mx, t.my end
      -- A wall stops the shell.
      local tt = U.ttype(t.mx, t.my)
      if tt == C.T_BUILDING or tt == C.T_HALFBUILD then return false, "wall", t.mx, t.my end
      -- A LIVE pillbox (any owner) in the path stops the shell; a dead one is
      -- passable rubble and doesn't.
      local plist = world.pill_at and world.pill_at[t.my * 256 + t.mx]
      if plist then
        -- Live-table check (see shot_path_obstacle_count): a stale index entry
        -- (captured/carried/replaced pill) must not phantom-block the shell.
        for _, e in ipairs(plist) do
          local p = e.id and world.pills[e.id]
          if p and not p.in_tank and (p.health or 0) > 0 and p.mx == t.mx and p.my == t.my then return false, "pill", t.mx, t.my end
        end
      end
    end
  end
  return false, "short"  -- trajectory ended without ever covering the pill tile
end

-- fox, foy (world units, optional): shoot from this float point in square
-- (cx, cy), not the square's centre (pt2_dbl.so_check: the standoff point
-- the tank fires from).
local function standoff_clear_shot(world, cx, cy, pill, aox, aoy, fox, foy)
  local ox = fox or bit.bor((bit.lshift(cx, 8)), 128)
  local oy = foy or bit.bor((bit.lshift(cy, 8)), 128)
  local tx = bit.lshift(pill.mx, 8) + (aox or 128)
  local ty = bit.lshift(pill.my, 8) + (aoy or 128)
  local tiles = cpf.simulate_shot(ox, oy, tx, ty, cpf.SHOT_TANK, 0)
  if not tiles then return true end  -- sim unavailable → don't over-reject
  return shot_tiles_clear(world, tiles, cx, cy, pill)
end
M.standoff_clear_shot = standoff_clear_shot

-- The whole gun steps (brad) that a float aim angle a can end on: floor(a)
-- and ceil(a) (one step when a is whole). The engine fires at the gun's
-- float angle, but the gun turns in steps and the aim lock
-- (steering.lua, in_range_aim) stops anywhere within 1 brad of the aim.
-- The engine draws the gun at ceil(a) (util.c utilGetFineDir). hvm23
-- r01_g05_chew (arena refit_dblso_off, p0 HELM): planned angle 230.402,
-- the tank fired at 231 and the shell clipped the partner pill (141,126).
function M.whole_gun_steps(a)
  a = a % 256
  local lo, hi = math.floor(a), math.ceil(a)
  if hi >= 256 then hi = hi - 256 end
  if lo == hi then return { lo } end
  return { lo, hi }
end

-- DBL_TAKE_MIN_LANE_BRAD / DBL_TAKE_WHOLE_STEP_AIM (Andrew Dec 21 2026,
-- hvm23 r01_g05_chew): the double-take shot test from the float point
-- (ox, oy) (world units) at the aim point (awx, awy) (world units) of
-- pill A. Returns ok, why, left, right, a0, bx, by:
--   why = "lane": the clear lane around the float aim angle a0 is
--         narrower than need brad on one side (left, right: how far it
--         reaches, at most the tested span; aim_lane.wide_enough);
--   why = "step:<angle>:<what>": the shell at that whole gun step
--         (M.whole_gun_steps) stops on <what> ("pill", "base", "wall",
--         "short") at square (bx, by) before it reaches A.
-- need <= 0 skips the lane test; steps = false skips the step test.
function M.dbl_shot_check(world, ox, oy, A, awx, awy, need, steps)
  local a0 = U.aim_at_f(ox / 256.0, oy / 256.0, awx / 256.0, awy / 256.0) % 256
  local left, right
  if need and need > 0 then
    local ok
    ok, left, right = M.aim_lane_wide(ox, oy, A.mx, A.my, world, awx, awy, need)
    if not ok then return false, "lane", left, right, a0 end
  end
  if steps ~= false then
    local cx, cy = bit.rshift(ox, 8), bit.rshift(oy, 8)
    for _, a in ipairs(M.whole_gun_steps(a0)) do
      local tiles = cpf.simulate_shot_angle(ox, oy, a, cpf.SHOT_TANK, 0)
      if tiles then
        local ok, what, bx, by = shot_tiles_clear(world, tiles, cx, cy, A)
        if not ok then
          return false, string.format("step:%d:%s", a, what), left, right, a0, bx, by
        end
      end
    end
  end
  return true, nil, left, right, a0
end

-- THE HUMAN IS DECOYING FOR US (C.HUMAN_DECOY_AWARE; orders.human_decoy_check
-- keeps state._human_decoy).  The two standoff costs for a spot at float
-- tile (sfx,sfy) on the pill at (pmx,pmy), or nil when no flag stands on
-- that pill.  Euclidean tiles throughout; the human at his last seen spot.
--   space  = HUMAN_DECOY_SPACING_COST * max(0, HUMAN_DECOY_MIN_TILES - d_sh)
--   behind = HUMAN_DECOY_BEHIND_COST
--            * max(0, (d_hp + HUMAN_DECOY_BEHIND_MARGIN) - d_sp)
-- d_sh spot-human, d_sp spot-pill centre, d_hp human-pill centre.
-- 2026-10-14 (Andrew, PR #510 review item 3): d_sh is the PROJECTED
-- distance (M.hd_proj_dist) when C.HUMAN_DECOY_PROJECTED is on, else the
-- straight distance.
-- Answers cost, space, behind, d_sh, d_sp, d_hp.  Every picker that adds the
-- cost prints these through M.human_decoy_txt.

-- The projected distance between float tiles (ax,ay) and (bx,by) round the
-- pill at (pmx,pmy): both are pushed out from the pill centre onto the
-- circle of radius R = C.PILL_FIRE_RANGE (the range the decoy check uses),
-- and the answer is the chord between the two points, 2 R sin(dtheta / 2).
-- The distance from the pill does not count.  A point on the pill centre
-- has no angle: then the straight distance is the answer.
function M.hd_proj_dist(pmx, pmy, ax, ay, bx, by)
  local pcx, pcy = pmx + 0.5, pmy + 0.5
  local ux, uy = ax - pcx, ay - pcy
  local vx, vy = bx - pcx, by - pcy
  if (ux * ux + uy * uy) < 1e-6 or (vx * vx + vy * vy) < 1e-6 then
    local dx, dy = ax - bx, ay - by
    return math.sqrt(dx * dx + dy * dy)
  end
  local R = C.PILL_FIRE_RANGE or 8
  local dth = math.abs(math.atan2(uy, ux) - math.atan2(vy, vx))
  if dth > math.pi then dth = 2 * math.pi - dth end
  return 2 * R * math.sin(dth / 2)
end

-- The spot-to-human distance the decoy rules use for a spot at float tile
-- (sfx,sfy) on the pill at (pmx,pmy): projected (C.HUMAN_DECOY_PROJECTED)
-- or straight.  nil when no decoy flag stands on that pill.
function M.hd_spot_dist(state, pmx, pmy, sfx, sfy)
  local f = state and state._human_decoy
  if not (f and f.pmx == pmx and f.pmy == pmy and f.hx and sfx) then return nil end
  local hx, hy = f.hx / 256, f.hy / 256
  if C.HUMAN_DECOY_PROJECTED then
    return M.hd_proj_dist(pmx, pmy, sfx, sfy, hx, hy)
  end
  local dx, dy = sfx - hx, sfy - hy
  return math.sqrt(dx * dx + dy * dy)
end

-- The re-pick's hard rule (C.HUMAN_DECOY_REPICK_MAX > 0): while the goal is
-- re-picking (goal._hd_hard), a spot within HUMAN_DECOY_MIN_TILES of the
-- human (M.hd_spot_dist) is not a choice.
function M.hd_hard_reject(state, pmx, pmy, sfx, sfy)
  local g = state and state.goal
  if not (g and g._hd_hard) then return false end
  local d = M.hd_spot_dist(state, pmx, pmy, sfx, sfy)
  return d ~= nil and d < (C.HUMAN_DECOY_MIN_TILES or 2)
end

-- 2026-10-14 (Andrew, PR #510 review item 3): THE STANDOFF IS NEVER ON AN
-- ALLY.  The visible ally tanks (util.human_ally_near's filter, bots too)
-- as a list of { mx, my, human }, or nil when both knobs are off or no ally
-- is in sight.  C.STANDOFF_AVOID_HUMAN_TILES = Chebyshev squares round a
-- human; C.STANDOFF_AVOID_ALLY_BOT = an ally bot's square.
-- state (optional): an ally BOT that is the decoy (state._human_decoy.bot,
-- C.HUMAN_DECOY_ALLY_BOTS) counts as a human here, so the ring round him
-- and the stopped-ally re-pick hold for him as for a human decoy.
function M.standoff_allies(info, state)
  local ht = C.STANDOFF_AVOID_HUMAN_TILES or 0
  local ab = C.STANDOFF_AVOID_ALLY_BOT
  if not info or (ht <= 0 and not ab) then return nil end
  local hf = state and state._human_decoy
  local decoy_bot = hf and hf.bot and hf.pn or nil
  local allies = info.allies or 0
  local bots   = info.player_bots or 0
  local me     = info.player_number
  local OT     = _G.OBJECT_TANK
  local OH     = _G.OBJECT_HOSTILE or 0
  local list
  for _, ob in ipairs(info.objects or {}) do
    local pn = ob.idnum or -1
    if ob.type == OT and pn >= 0 and pn ~= me
       and bit.band(ob.info or 0, OH) == 0
       and bit.band(allies, bit.lshift(1, pn)) ~= 0 then
      local human = bit.band(bots, bit.lshift(1, pn)) == 0
                    or (pn == decoy_bot and ht > 0)
      if (human and ht > 0) or (not human and ab) then
        list = list or {}
        list[#list + 1] = { mx = bit.rshift(ob.x or 0, 8), my = bit.rshift(ob.y or 0, 8),
                            x = ob.x, y = ob.y, human = human, pn = pn }
      end
    end
  end
  return list
end

-- The ally whose square (or, for a human, ring) holds tile (mx,my), or nil.
function M.standoff_ally_hit(list, mx, my)
  if not list then return nil end
  local ht = C.STANDOFF_AVOID_HUMAN_TILES or 0
  for _, a in ipairs(list) do
    if a.human then
      if math.abs(a.mx - mx) <= ht and math.abs(a.my - my) <= ht then return a end
    elseif a.mx == mx and a.my == my then
      return a
    end
  end
  return nil
end

-- How bad a spot is for the two rules: 0 = fine, 1 = on an ally (the ally
-- rule), 2 = inside the re-pick's hard rule.  A picker takes the best spot
-- of the lowest level it has; with only level 1 and 2 spots the pick is as
-- before.
function M.standoff_spot_level(state, list, pmx, pmy, mx, my, sfx, sfy)
  if pmx and M.hd_hard_reject(state, pmx, pmy, sfx or (mx + 0.5), sfy or (my + 0.5)) then
    return 2
  end
  if M.standoff_ally_hit(list, mx, my) then return 1 end
  return 0
end

function M.human_decoy_cost(state, pmx, pmy, sfx, sfy)
  local f = state and state._human_decoy
  if not (f and f.pmx == pmx and f.pmy == pmy and f.hx and sfx) then return nil end
  local hx, hy = f.hx / 256, f.hy / 256
  local pcx, pcy = pmx + 0.5, pmy + 0.5
  local bx, by = sfx - pcx, sfy - pcy
  local cx, cy = hx - pcx, hy - pcy
  local d_sh = M.hd_spot_dist(state, pmx, pmy, sfx, sfy)
  local d_sp = math.sqrt(bx * bx + by * by)
  local d_hp = math.sqrt(cx * cx + cy * cy)
  local space  = (C.HUMAN_DECOY_SPACING_COST or 0)
                 * math.max(0, (C.HUMAN_DECOY_MIN_TILES or 0) - d_sh)
  local behind = (C.HUMAN_DECOY_BEHIND_COST or 0)
                 * math.max(0, (d_hp + (C.HUMAN_DECOY_BEHIND_MARGIN or 0)) - d_sp)
  return space + behind, space, behind, d_sh, d_sp, d_hp
end

-- 2026-10-14 (Andrew): NO OWN BLOCKERS ON A DECOY PILL
-- (C.HUMAN_DECOY_NO_BLOCKERS).  True while the decoy flag
-- (state._human_decoy, human or ally bot) stands on this goal's pill: the
-- ally's blocker is the cover, so the bot builds no wall of its own.
function M.hd_no_blockers(state, goal)
  if not C.HUMAN_DECOY_NO_BLOCKERS then return false end
  if goal and goal._hn_dbl then return false end   -- it builds nothing (hn_free_dbl)
  local f = state and state._human_decoy
  return f ~= nil and goal ~= nil and f.tid == goal.target_id
end

-- HUMAN_NEAR_KEEP_FREE_DBL (2026-12-28): with a human team-mate near, or an
-- ally as decoy on the pill, a take is planned with no shield scan, and the
-- double take plan comes from that scan. The reason for the skip is the wait
-- for trees and walls. A double take that is safe on the blockers that stand
-- now has no such wait, so it keeps its plan. True when this bot's own
-- double take cache has a fresh entry on the pill that qualifies and builds
-- nothing (no wall, no pill to place), or its last entry there qualified.
function M.hn_free_dbl(state, goal, world, info, human_near)
  if not C.HUMAN_NEAR_KEEP_FREE_DBL then return false end
  if not (goal and goal._is_ppt and goal.target_id) or goal._blitz then return false end
  if state.is_pill_suicider or C.PPT_NEVER then return false end
  if not (human_near or M.hd_no_blockers(state, goal)) then return false end
  local D = require("pt2_dbl")
  local now = state.tick or 0
  local e = D.peek(state, world, info, goal.target_id, now)
  local ok, why = D.qualifies(e, info)
  -- The entry can go stale (250 ticks) while the take waits in
  -- plan_position. The last answer stands then; hn_dbl_check judges the plan.
  local last = not e and D.last_q(state, goal.target_id) or nil
  if last then ok, why = true, nil end
  if e and ok and ((e.walls or 0) > 0 or (e.pills or 0) > 0) then ok, why = false, "builds" end
  if _G._PRINT2_ENABLED then
    print2(string.format("HUMAN_NEAR_DBL t=%d pill#%s human=%s chain=%s walls=%s pills=%s age=%s -> %s",
      now, tostring(goal.target_id), tostring(human_near), e and table.concat(e.ids, "-") or last or "-",
      tostring(e and e.walls), tostring(e and e.pills), e and tostring(now - (e.tick or now)) or "-",
      ok and "keep the double take" or "no: " .. tostring(why)))
  end
  return ok and true or false
end

-- The scan's answer for such a take. The map can have changed since the
-- cache entry (a blocker fell), so the plan the take got must still kill two
-- pills and build nothing. If not, the take goes on as every take near a
-- human does: no shield. True when it dropped the plan.
function M.hn_dbl_check(state, goal, sscan)
  if not goal._hn_dbl then return false end
  local w = sscan and sscan.best
  local aim = w and w.best_aim_idx and w.aims and w.aims[w.best_aim_idx]
  local n = aim and aim.potential_blockers and #aim.potential_blockers or 0
  local kills = sscan and sscan.pt2 and goal._pt2 and goal._pt2.kills or 0
  if kills >= 2 and n == 0 then return false end
  goal._hn_dbl = nil
  goal._is_ppt = false
  goal._pt2 = nil
  if _G._PRINT2_ENABLED then
    print2(string.format("HUMAN_NEAR_DBL_DROP t=%d pill#%s kills=%d build=%d -> no shield",
      state.tick or 0, tostring(goal.target_id), kills, n))
  end
  return true
end

-- plan_position's PPT call: a decoy pill is not a protected take.  Clears
-- goal._is_ppt (goal._shield_scan_pending stays nil: no shield scan) and
-- logs PPT_SKIP reason=human_decoy.  True when it cleared it.
function M.hd_ppt_skip(state, goal, pmx, pmy, pill_hp)
  if not (goal and goal._is_ppt and M.hd_no_blockers(state, goal)) then return false end
  goal._is_ppt = false
  if _G._PRINT2_ENABLED then
    print2(string.format("PPT_SKIP t=%d reason=human_decoy pill=(%d,%d) hp=%d p%s",
      state.tick or 0, pmx or -1, pmy or -1, pill_hp or -1, tostring(state._human_decoy.pn)))
  end
  return true
end

-- The wall commit at the end of approach: no walls on a decoy pill.
-- Answers needs_build, why_no_build.
function M.hd_wall_commit(state, goal, needs_build, why, npots)
  if not (needs_build and M.hd_no_blockers(state, goal)) then return needs_build, why end
  if _G._PRINT2_ENABLED then
    print2(string.format("HUMAN_DECOY_NO_BLOCKERS t=%d pill=%s p%s walls=%d",
      state.tick or 0, tostring(goal.target_id), tostring(state._human_decoy.pn), npots or 0))
  end
  return false, "decoy: no own blockers"
end

-- The two terms written out, so the sum can be worked by hand.
function M.human_decoy_txt(cost, space, behind, d_sh, d_sp, d_hp)
  return string.format(
    "hd %.1f = space %.1f [%g*max(0,%g-%.2f)] + behind %.1f [%g*max(0,(%.2f+%g)-%.2f)]",
    cost or 0, space or 0, C.HUMAN_DECOY_SPACING_COST or 0, C.HUMAN_DECOY_MIN_TILES or 0,
    d_sh or 0, behind or 0, C.HUMAN_DECOY_BEHIND_COST or 0, d_hp or 0,
    C.HUMAN_DECOY_BEHIND_MARGIN or 0, d_sp or 0)
end

-- C.STANDOFF_DRIVE_PILLS: true when the drive line (x0,y0)-(x1,y1) from a
-- SETUP point to a standoff is blocked by a wall, a half wall, a live pill
-- (any owner; the terrain map never shows pills) or a hostile base. The
-- square (skip_mx, skip_my) (the standoff square) is not tested. Returns
-- blocked, mx, my, what.
function M.drive_line_blocked(world, x0, y0, x1, y1, skip_mx, skip_my)
  local bmx, bmy, what
  U.line_walk_tiles(x0, y0, x1, y1, function(lx, ly)
    if lx == skip_mx and ly == skip_my then return nil end
    local wt = U.ttype(lx, ly)
    if wt == C.T_BUILDING or wt == C.T_HALFBUILD or wt == C.T_PILLBOX then
      bmx, bmy, what = lx, ly, "wall"; return true
    end
    local key = ly * 256 + lx
    local be = world and world.base_at and world.base_at[key]
    if be and be.base and be.base.owner == "hostile" then
      bmx, bmy, what = lx, ly, "base"; return true
    end
    local plist = world and world.pill_at and world.pill_at[key]
    if plist then
      for _, e in ipairs(plist) do
        if e.pill and (e.pill.health or 0) > 0 then
          bmx, bmy, what = lx, ly, "pill#" .. tostring(e.pill.id); return true
        end
      end
    end
    return nil
  end)
  return bmx ~= nil, bmx, bmy, what
end

local function score_standoff(world, cx, cy, pill, info, orbit_radius)
  if not U.in_map(cx, cy) then return math.huge end

  -- Must have a clear shot to the pill (no wall or hostile base in the way).
  if not standoff_clear_shot(world, cx, cy, pill) then return math.huge end

  -- Drive-in path: the tank holds at the SETUP point (behind the standoff, out
  -- of pill range) and charges to the standoff on GO. That short radial segment
  -- must be cleanly drivable — TREES are fine (cover / the tank pushes through),
  -- but a wall, pillbox, or enemy base in the way blocks the charge, so reject
  -- the spot. Same setup radius as blitz_commit_negotiated (ideal-floored).
  do
    local pdx, pdy = cx - pill.mx, cy - pill.my
    local plen = math.max(0.001, math.sqrt(pdx * pdx + pdy * pdy))
    local ux, uy = pdx / plen, pdy / plen
    local setup_dist = (C.ATTACK_PILL_STANDOFF or 7.4) + (C.ATTACK_APPROACH_OFFSET or 2.25)
    local sfx = (pill.mx + 0.5) + ux * setup_dist
    local sfy = (pill.my + 0.5) + uy * setup_dist
    local drive_blocked = false
    if C.STANDOFF_DRIVE_PILLS then
      if M.drive_line_blocked(world, sfx, sfy, cx + 0.5, cy + 0.5, cx, cy) then
        return math.huge
      end
    end
    U.line_walk(sfx, sfy, cx + 0.5, cy + 0.5, function(wx, wy)
      if wx == cx and wy == cy then return end  -- standoff tile itself is fine
      local wt = U.ttype(wx, wy)
      if wt == C.T_BUILDING or wt == C.T_HALFBUILD or wt == C.T_PILLBOX then
        drive_blocked = true; return true
      end
      local be = world.base_at and world.base_at[wy * 256 + wx]
      if be and be.base and be.base.owner == "hostile" then
        drive_blocked = true; return true
      end
    end)
    if drive_blocked then return math.huge end
  end

  -- Forest tiles on the shot path are destroyed by each shell fired.
  -- Prefer angles that don't waste trees the brain may want to farm later.
  local trees_destroyed = forest_tiles_on_path(cx, cy, pill.mx, pill.my)

  local tt        = U.ttype(cx, cy)
  local land_cost = C.TERRAIN_COST_LAND[tt] or 9999

  -- C.STANDOFF_NO_WATER: never a boat or deep sea square, and a river square
  -- only when the pill is nearly dead (pick_standoff skips these squares
  -- before it scores them; this keeps any other caller honest too).
  if ST.water_spot_rejected(cx, cy, pill) then return math.huge end

  -- Walls/impassable non-water: completely unusable
  if land_cost >= 9999 and not U.is_water(tt) then
    return math.huge
  end

  -- Water standoff: only valid when every tile between here and the pill is also
  -- water, meaning the shell clears the water and strikes the pill at the edge.
  -- Otherwise the shell hits the first land square it encounters, not the pill —
  -- making this position completely useless for the attack.
  if U.is_water(tt) then
    if not water_corridor_to(cx, cy, pill.mx, pill.my) then
      return math.huge
    end
  end

  -- Water at standoff (edge case — pill is right at water boundary):
  -- penalise heavily because the boat can be destroyed by return fire and
  -- the tank ends up stranded in open water.
  local water_pen = 0
  if tt == C.T_RIVER   then
    -- C.STANDOFF_NO_WATER: a river standoff is left only for a nearly dead
    -- pill, and it pays C.STANDOFF_RIVER_LOWHP_PENALTY (default 150 = the old
    -- value). Knob off: 150 as before.
    water_pen = C.STANDOFF_NO_WATER and (C.STANDOFF_RIVER_LOWHP_PENALTY or 150) or 150
  end
  if tt == C.T_DEEPSEA then water_pen = 300 end

  -- Pushback: terrain in the direction the tank gets shoved when hit.
  -- Any terrain that slows or blocks movement is dangerous: buildings trap you
  -- while the pill keeps firing, slow terrain (swamp/rubble/crater) leaves you
  -- unable to manoeuvre away, water kills you outright.
  -- Penalty per tile type — higher = harder to escape while taking damage.
  local PUSH_PEN = {
    [C.T_DEEPSEA]   = 400,  -- instant death without boat
    [C.T_RIVER]     = 200,  -- very slow without boat, easily killed
    [C.T_BUILDING]  = 350,  -- impassable: completely stuck while being shot
    [C.T_HALFBUILD] = 350,  -- impassable: same
    [C.T_SWAMP]     = 100,  -- speed 4 — sitting duck
    [C.T_RUBBLE]    = 100,  -- speed 4 — sitting duck
    [C.T_CRATER]    = 100,  -- speed 4 — sitting duck
    [C.T_FOREST]    = 20,   -- slightly slow but provides cover
    -- ROAD/GRASS/REFBASE/BOAT = 0 (fast escape)
  }
  local pdx_raw = cx - pill.mx
  local pdy_raw = cy - pill.my
  local plen    = math.max(1, math.sqrt(pdx_raw * pdx_raw + pdy_raw * pdy_raw))
  local push_dx = pdx_raw / plen
  local push_dy = pdy_raw / plen
  local pushback_pen = 0
  for step = 1, 5 do
    local bx = U.mclamp(math.floor(cx + push_dx * step + 0.5))
    local by = U.mclamp(math.floor(cy + push_dy * step + 0.5))
    local bt = U.ttype(bx, by)
    local pen = PUSH_PEN[bt] or 0
    if pen > 0 then
      -- Closer steps hurt more: weight 1.0 / 0.7 / 0.5 / 0.35 / 0.2
      local weight = math.max(0.2, 1.0 - (step - 1) * 0.2)
      pushback_pen = pushback_pen + pen * weight
    end
  end
  -- Proximity scan: hazardous terrain within radius 4 adds penalty regardless
  -- of exact pushback direction.  Multiple hits from the pill can push the tank
  -- sideways, the boat gets dropped on the first land tile (leaving it behind),
  -- and even a single recoil can reach water 3 tiles away.
  -- Weight falls off with Chebyshev distance so adjacent tiles hurt most.
  for dy = -4, 4 do
    for dx = -4, 4 do
      local d = math.max(math.abs(dx), math.abs(dy))  -- Chebyshev distance
      if d >= 1 then
        local nx, ny = U.mclamp(cx + dx), U.mclamp(cy + dy)
        local npen = PUSH_PEN[U.ttype(nx, ny)] or 0
        if npen > 0 then
          -- weight: 0.5 at d=1, 0.35 at d=2, 0.2 at d=3, 0.1 at d=4
          local w = math.max(0.1, 0.65 - d * 0.15)
          pushback_pen = pushback_pen + npen * w
        end
      end
    end
  end

  -- Crossfire from all OTHER hostile/neutral pills in range of this tile
  -- (the target pill itself is excluded — we expect to be shot at by it).
  -- Weighted heavily (×8): taking fire from a second pill while engaged
  -- with the target is devastating and worth a significant detour to avoid.
  local crossfire = 0
  for _, pm in pairs(world.pills) do
    if (pm.mx ~= pill.mx or pm.my ~= pill.my)
       and (pm.owner == "hostile" or pm.owner == "neutral")
       and pm.health > 0 then
      local d = U.rdist(cx, cy, pm.mx, pm.my)
      if d <= C.PILL_RANGE_MAP then
        local proximity = 1.0 - d / (C.PILL_RANGE_MAP + 1)
        -- PILL_DANGER_MULT scales this as it scales the pill grid.
        crossfire = crossfire + (C.PILL_DANGER_BASE
                    + C.PILL_DANGER_ANGER * (pm.anger or 0)) * proximity * 8
                    * (C.PILL_DANGER_MULT or 1.0)
      end
    end
  end

  -- Approach cost from the tank's current position.
  -- Use KIND_NORMAL Dijkstra (full danger) — we're navigating to a firing
  -- position, not through the pill, so full danger applies.
  -- Falls back to straight-line estimate if Dijkstra hasn't reached this tile.
  local tmx    = bit.rshift(info.tankx, 8)
  local tmy    = bit.rshift(info.tanky, 8)
  local ammo   = (info.shells or 0) + (info.mines or 0)
  local approach = cpf.dijkstra_lookup_by_kind(cpf.KIND_NORMAL, cx, cy, info.inboat and 1 or 0)
  if approach >= 1e29 then
    approach = cpf.estimate_cost(tmx, tmy, cx, cy, info.inboat and 1 or 0)
  end

  -- Approach exposure: penalise routes that cross slow terrain within the
  -- target pill's firing range.  On swamp/rubble/crater the tank moves at
  -- speed 4, too slow to dodge pill shots — each such tile means eating
  -- unavoidable damage on the way in.  Fast terrain (grass/road) is fine:
  -- the tank can outrun pill aim at range.
  local SLOW_IN_RANGE = {
    [C.T_SWAMP]  = true,
    [C.T_RUBBLE] = true,
    [C.T_CRATER] = true,
  }
  local approach_exposure = 0
  local adist = U.mdist(tmx, tmy, cx, cy)
  if adist > 0 then
    local asteps = math.min(adist, 30)
    for i = 1, asteps do
      local t  = i / asteps
      local ax = U.mclamp(math.floor(tmx + (cx - tmx) * t + 0.5))
      local ay = U.mclamp(math.floor(tmy + (cy - tmy) * t + 0.5))
      if SLOW_IN_RANGE[U.ttype(ax, ay)]
         and U.rdist(ax, ay, pill.mx, pill.my) <= C.PILL_RANGE_MAP then
        approach_exposure = approach_exposure + C.APPROACH_SLOW_IN_RANGE_PEN
      end
    end
  end

  -- Escape cost: always in land mode — the tank will be on foot when it needs
  -- to escape (boat is dropped on first land tile when approaching standoff).
  local escape_cost = 0
  local best_escape = math.huge
  for _, b in pairs(world.bases) do
    if b.owner == "friendly" or b.owner == "neutral" then
      local ec = cpf.estimate_cost(cx, cy, b.mx, b.my, 0)
      if ec < best_escape then best_escape = ec end
    end
  end
  if best_escape < math.huge then escape_cost = best_escape * 0.2 end

  -- Each forest tile on the shot path costs ~80: meaningful enough to prefer a
  -- clear angle, but less than the water/pushback penalties so it doesn't block
  -- the only viable position on an enclosed map.
  local tree_pen = trees_destroyed * 80

  -- Orbit path penalty: for circle-strafe attacks (bpc), check the terrain the
  -- tank will drive through while orbiting.  Sample 8 points on the orbit arc
  -- (±90° from the candidate's angle around the pill) and penalize slow or
  -- hazardous tiles.  This ensures the planner picks a starting position where
  -- the tank can orbit smoothly on fast terrain.
  local orbit_pen = 0
  if orbit_radius then
    local base_angle = math.atan(cx - pill.mx, -(cy - pill.my))
    local ORBIT_PEN = {
      [C.T_DEEPSEA]   = 500,
      [C.T_RIVER]     = 250,
      [C.T_BUILDING]  = 400,
      [C.T_HALFBUILD] = 400,
      [C.T_SWAMP]     = 120,
      [C.T_RUBBLE]    = 120,
      [C.T_CRATER]    = 120,
      [C.T_FOREST]    = 15,
    }
    -- Sample a half-circle in each direction (the tank will orbit through these)
    for step = -4, 4 do
      if step ~= 0 then
        local a = base_angle + step * (math.pi / 4)  -- 45° increments, ±180°
        local ox = U.mclamp(math.floor(pill.mx + math.sin(a) * orbit_radius + 0.5))
        local oy = U.mclamp(math.floor(pill.my - math.cos(a) * orbit_radius + 0.5))
        local ott = U.ttype(ox, oy)
        local open = ORBIT_PEN[ott] or 0
        if open > 0 then
          -- Closer arc steps (±45°, ±90°) matter more than far ones (±135°, ±180°)
          local weight = math.max(0.3, 1.0 - math.abs(step) * 0.15)
          orbit_pen = orbit_pen + open * weight
        end
      end
    end
  end

  -- Threat map penalty: use the unified threat grid (pills + enemy tanks) to
  -- penalise standoff positions in high-threat areas.  The crossfire term above
  -- only considers pills visible in world.pills; the threat grid also captures
  -- tank presence zones.  Scale by 2× so it meaningfully influences the score
  -- without dominating terrain/pushback penalties.
  local threat_pen = threat.at(cx, cy) * 2

  -- Influence bias: prefer standing on the friendly side of the pill so a
  -- retreat after the exchange lands in our territory, not deep in the
  -- enemy's. Friendly influence is positive, hostile is negative — negating
  -- converts to a penalty (hostile tile bad, friendly tile bonus).
  local influence_pen = -(cpf.influence_at(cx, cy) or 0)
                        * C.ATTACK_STANDOFF_INFLUENCE_WEIGHT

  -- Friendly pill interaction: a friendly pill BETWEEN us and the target
  -- (closer to the target) absorbs enemy fire — bonus. A friendly pill
  -- BEHIND us (further from the target, on the shot path outward) blocks
  -- our shells — penalty like a wall.
  local fpill_barrier_bonus = 0
  local fpill_behind_pen = 0
  for _, fp in pairs(world.pills) do
    if fp.owner == "friendly" and fp.health > 0 then
      local d_fp_target = U.rdist(fp.mx, fp.my, pill.mx, pill.my)
      local d_fp_us = U.rdist(fp.mx, fp.my, cx, cy)
      local d_total = U.rdist(cx, cy, pill.mx, pill.my)
      if d_fp_target < (d_total - 1) and d_fp_us < d_total and d_fp_target >= 1 then
        -- Between us and the target, at least 1 tile inside our standoff
        -- radius (not flush against us) — real shield position.
        fpill_barrier_bonus = fpill_barrier_bonus + C.FPILL_BARRIER_BONUS
      elseif d_fp_target > d_total and d_fp_us <= 3 then
        -- Behind us (further from target), close enough to block shots
        fpill_behind_pen = fpill_behind_pen + 200
      end
    end
  end

  return approach + water_pen + pushback_pen + crossfire + escape_cost + tree_pen
       + approach_exposure + orbit_pen + threat_pen + influence_pen
       + fpill_behind_pen - fpill_barrier_bonus
end

M._score_standoff = score_standoff   -- unit tests (test_standoff_no_water)

-- C.SETUP_NO_WATER: the setup leg cost of standoff square (cx, cy) for
-- pick_standoff (setup_water.spot_cost on the square centre; the setup
-- point lies on the line from the pill centre). nil = no usable leg.
local function sw_square_cost(pill, cx, cy)
  local dx, dy = cx - pill.mx, cy - pill.my
  local dl = math.sqrt(dx * dx + dy * dy)
  if dl <= 0 then return 0 end
  return SW.spot_cost(cx + 0.5, cy + 0.5, dx / dl, dy / dl)
end

-- Enumerate candidate standoff positions around `pill` and pick the best scored one.
-- Samples multiple radii (max range down to max-2) so that if the ring at exactly
-- shell range lands on walls, nearby passable tiles are still considered.
-- Falls back to the closest candidate if none have finite scores (e.g. pill in open water).
function M.pick_standoff(world, info, pill, state, standoff_override, orbit_radius, quiet)
  local R_MAX = standoff_override or C.ATTACK_PILL_STANDOFF
  local R_MIN = R_MAX   -- stay on the circle edge, don't go closer
  local N     = C.ATTACK_PLAN_DIRS
  local tmx   = bit.rshift(info.tankx, 8)
  local tmy   = bit.rshift(info.tanky, 8)

  local best_score = math.huge
  local best_mx, best_my = nil, nil
  local fallback_dist = math.huge
  local fallback_mx, fallback_my = nil, nil
  -- Clear-shot fallback: the closest standable candidate that the shell sim says
  -- actually reaches the pill. Used when NO candidate passes the full scorer, so
  -- we never fall back onto a base/wall-blocked tile and shell the obstacle.
  local fb_clear_dist = math.huge
  local fb_clear_mx, fb_clear_my = nil, nil
  -- Hoist viz toggle for the candidate-overlay emissions below.
  local v_take = BRAIN_DEBUG_MODE and viz.is_on("pill_take_target")
  -- 2026-10-14 (Andrew, PR #510 review item 3): the ally rule and the
  -- decoy re-pick's hard rule (M.standoff_spot_level).  lvl_best[k] = the
  -- best scored spot of level k or lower; the pick takes the lowest level
  -- that has one, so with every spot at level 1 or 2 it is as before.
  local allies = M.standoff_allies(info, state)
  local hard   = state and state.goal and state.goal._hd_hard
  local lvl_on = allies or hard
  local lvl_best = lvl_on and { {}, {} } or nil
  local n_lvl = 0
  -- HUMAN_DECOY_CAND: the spots with human-decoy costs (the summary line).
  local n_hd = 0
  local hd_rows = C.HUMAN_DECOY_CAND_LOG and _G._PRINT2_ENABLED

  local seen = {}
  for R = R_MAX, R_MIN, -1 do
    -- Slight penalty for shorter radii: each tile closer = more pill damage taken.
    -- 20 per tile makes radius 6 cost +20 and radius 5 cost +40 vs radius 7.
    local range_pen = (R_MAX - R) * 20
    for i = 0, N - 1 do
      local angle = i * (2 * math.pi / N)
      local cx = U.mclamp(math.floor(pill.mx + math.sin(angle) * R + 0.5))
      local cy = U.mclamp(math.floor(pill.my - math.cos(angle) * R + 0.5))
      local ck = U.mkey(cx, cy)
      -- STAY_AREA (C.STAY_AREA): no standoff outside the area (off = always in).
      if not seen[ck] and not (state and state._blitz_reject and state._blitz_reject[ck])
         and U.stay_in(cx, cy)
         -- C.STANDOFF_NO_WATER: a boat / deep sea / (pill not nearly dead)
         -- river square is no candidate, not even the closest fallback.
         and not ST.skip(state, "pick_standoff", cx, cy, pill, nil)
         -- C.SETUP_NO_WATER: no candidate whose setup leg is unusable.
         and not (C.SETUP_NO_WATER and sw_square_cost(pill, cx, cy) == nil) then
        seen[ck] = true
        -- Always track closest as fallback
        local d = U.rdist(tmx, tmy, cx, cy)
        if d < fallback_dist then
          fallback_dist = d; fallback_mx = cx; fallback_my = cy
        end
        -- Closest STANDABLE candidate with a verified clear shot (sim) — the
        -- preferred fallback when nothing passes the full scorer.
        if d < fb_clear_dist then
          local _tt = U.ttype(cx, cy)
          if not U.is_water(_tt) and (C.TERRAIN_COST_LAND[_tt] or 9999) < 9999
             and standoff_clear_shot(world, cx, cy, pill) then
            fb_clear_dist = d; fb_clear_mx = cx; fb_clear_my = cy
          end
        end
        local score = score_standoff(world, cx, cy, pill, info, orbit_radius)
        if score < math.huge then score = score + range_pen end
        -- C.SETUP_NO_WATER: a river leg costs SETUP_RIVER_PENALTY.
        if score < math.huge and C.SETUP_NO_WATER then
          score = score + (sw_square_cost(pill, cx, cy) or 0)
        end
        -- The human-decoy costs (C.HUMAN_DECOY_AWARE; nil with no flag on
        -- this pill).
        if score < math.huge and state and state._human_decoy then
          local hc, hs, hb, d1, d2, d3 = M.human_decoy_cost(state, pill.mx, pill.my, cx + 0.5, cy + 0.5)
          if hc then
            n_hd = n_hd + 1
            if hd_rows then
              print2(string.format("HUMAN_DECOY_CAND src=pick_standoff (%d,%d) R=%d score %.1f = base(score_standoff+range_pen) %.1f + %s",
                cx, cy, R, score + hc, score, M.human_decoy_txt(hc, hs, hb, d1, d2, d3)))
            end
            score = score + hc
          end
        end
        local tt   = U.ttype(cx, cy)
        local trees_on_path = forest_tiles_on_path(cx, cy, pill.mx, pill.my)
        if C.LOG_STANDOFF_CANDIDATES then
          print(string.format(
            TAG .. "   cand (%d,%d) R=%d tt=%d score=%s trees_hit=%d",
            cx, cy, R, tt,
            score >= math.huge and "INF" or string.format("%.1f", score),
            trees_on_path))
        end
        if score < best_score then
          best_score = score; best_mx = cx; best_my = cy
        end
        if lvl_on and score < math.huge then
          local lv = M.standoff_spot_level(state, allies, pill.mx, pill.my, cx, cy)
          if lv > 0 then n_lvl = n_lvl + 1 end
          for k = lv, 1 do
            local b = lvl_best[k + 1]
            if not b.s or score < b.s then b.s, b.mx, b.my = score, cx, cy end
          end
        end

        -- Overlay: show candidate positions with color-coded scores
        if v_take then
          if score >= math.huge then
            -- Unreachable: dim red
            viz.rect("pill_take_target", cx, cy, cx + 1, cy + 1, 100, 0, 0, 60)
          elseif score == best_score then
            -- Currently best: bright green (will be overwritten by final pick)
          else
            -- Scored: yellow-to-red gradient based on relative cost
            local rel = math.min(1.0, score / math.max(1, best_score * 3))
            local r = math.floor(255 * rel)
            local g = math.floor(255 * (1 - rel))
            viz.rect("pill_take_target", cx, cy, cx + 1, cy + 1, r, g, 0, 50)
          end
        end
      end
    end
  end

  -- The ally rule and the hard rule: the best spot of the lowest level.
  if lvl_on and n_lvl > 0 then
    local b = (lvl_best[1].s and lvl_best[1]) or (lvl_best[2].s and lvl_best[2]) or nil
    if _G._PRINT2_ENABLED and not quiet then
      print2(string.format("STANDOFF_ALLY_RULE src=pick_standoff pill=(%d,%d) ruled_out=%d best=(%s,%s) -> %s",
        pill.mx, pill.my, n_lvl, tostring(best_mx), tostring(best_my),
        b and string.format("(%d,%d) %.1f", b.mx, b.my, b.s) or "none left, as before"))
    end
    if b then best_score, best_mx, best_my = b.s, b.mx, b.my end
  end

  -- Prefer a fully-scored pick; then the closest verified clear-shot tile; only
  -- as a last resort the blind closest (may be blocked — but at that point no
  -- orbit position has any shot at the pill, so the take will bail elsewhere).
  local smx = best_mx or fb_clear_mx or fallback_mx
  local smy = best_my or fb_clear_my or fallback_my
  -- HUMAN_DECOY_CAND summary: the spot picked and its human-decoy terms
  -- (worked out again for that one spot; the cost has no side effects).
  if n_hd > 0 and _G._PRINT2_ENABLED and not quiet then
    local hc, hs, hb, d1, d2, d3
    if smx then hc, hs, hb, d1, d2, d3 = M.human_decoy_cost(state, pill.mx, pill.my, smx + 0.5, smy + 0.5) end
    local scored = best_mx ~= nil and best_score < math.huge
    print2(string.format("HUMAN_DECOY_CAND src=pick_standoff pick=(%s,%s) %s cands=%d %s",
      tostring(smx), tostring(smy),
      scored and string.format("score %.1f = base %.1f + hd %.1f", best_score, best_score - (hc or 0), hc or 0)
        or "fallback (no scored spot)",
      n_hd, hc and M.human_decoy_txt(hc, hs, hb, d1, d2, d3) or "hd none"))
  end
  -- A probe (quiet: hd_repick_has_spot asks whether a spot exists) adopts
  -- no plan, so it draws and prints nothing.
  if smx and not quiet then
    if v_take then
      -- Overlay: mark chosen standoff with bright green circle
      viz.circle("pill_take_target", smx + 0.5, smy + 0.5, 0.45, 0, 255, 0, 220)
      -- Line from pill to chosen standoff (green)
      viz.line("pill_take_target", pill.mx + 0.5, pill.my + 0.5, smx + 0.5, smy + 0.5, 0, 255, 0, 100)
    end
    print(string.format(TAG .. " ATTACK PLAN: pill@(%d,%d) standoff=(%d,%d) score=%s",
          pill.mx, pill.my, smx, smy,
          best_score >= math.huge and "INF(fallback)" or string.format("%.1f", best_score)))
  end
  return smx, smy
end

-- =========================================================================
-- Wall-shield attack planner
-- =========================================================================
-- Pick a wall tile 1 tile from the pill, between the pill and the tank's
-- approach direction.  Then pick a standoff tile ~5 tiles from the pill
-- behind the wall on the same line.  Returns wall_mx, wall_my, stand_mx,
-- stand_my or nil if no valid wall-shield position exists.

local function pick_wall_shield(world, info, pill, state)
  if not C.WALL_SHIELD_ENABLED then return nil end
  if (info.trees or 0) < C.WALL_SHIELD_MIN_TREES then return nil end
  -- Don't attempt in a boat
  if info.inboat then return nil end

  local tmx = bit.rshift(info.tankx, 8)
  local tmy = bit.rshift(info.tanky, 8)
  local pmx, pmy = pill.mx, pill.my

  -- Direction from pill to tank (approach angle)
  local dx = tmx - pmx
  local dy = tmy - pmy
  local len = math.sqrt(dx * dx + dy * dy)
  if len < 2 then return nil end  -- too close already

  local ux, uy = dx / len, dy / len

  -- Try the primary angle and rotations of ±30°, ±60° to find a buildable wall tile
  local candidates = {}
  local angles = { 0, 0.52, -0.52, 1.05, -1.05 }  -- radians: 0, ±30°, ±60°
  for _, ang in ipairs(angles) do
    local cos_a = math.cos(ang)
    local sin_a = math.sin(ang)
    local rx = ux * cos_a - uy * sin_a
    local ry = ux * sin_a + uy * cos_a

    -- Wall tile: 1 tile from pill in this direction
    local wmx = math.floor(pmx + rx * C.WALL_SHIELD_WALL_DIST + 0.5)
    local wmy = math.floor(pmy + ry * C.WALL_SHIELD_WALL_DIST + 0.5)
    wmx = U.mclamp(wmx); wmy = U.mclamp(wmy)

    -- Wall tile must be buildable (grass, rubble, swamp, crater, road, or already a wall)
    local wtt = U.ttype(wmx, wmy)
    local buildable = (wtt == C.T_GRASS or wtt == C.T_RUBBLE or wtt == C.T_SWAMP
                       or wtt == C.T_CRATER or wtt == C.T_ROAD or wtt == C.T_BUILDING
                       or wtt == C.T_HALFBUILD or wtt == C.T_FOREST)
    -- Can't build on water, deep sea, bases, pills
    if not buildable then goto next_angle end
    -- Wall tile must not be the pill tile itself
    if wmx == pmx and wmy == pmy then goto next_angle end

    -- Standoff tile: offset ~25° from the wall direction so shells clear the wall.
    -- The wall blocks pill return fire (adjacent to pill on our side) but the tank
    -- shoots at an angle that misses the wall tile.  Try +25° and -25° offsets at
    -- distances 7 then 6 (max shell range down to 1 less) to find a position with
    -- clear LOS to the pill that doesn't pass through the wall.
    local smx, smy = nil, nil
    local off_rad = math.rad(C.WALL_SHIELD_STANDOFF_ANGLE_OFFSET)
    -- Try offset angles first, then 0° as fallback (directly behind wall)
    local offsets = { off_rad, -off_rad, off_rad * 2, -off_rad * 2, 0 }
    for _, sdist in ipairs({ C.WALL_SHIELD_STANDOFF, C.WALL_SHIELD_STANDOFF - 1, C.WALL_SHIELD_STANDOFF + 1 }) do
      for _, off in ipairs(offsets) do
        local cos_o = math.cos(off)
        local sin_o = math.sin(off)
        local ox = rx * cos_o - ry * sin_o
        local oy = rx * sin_o + ry * cos_o
        local cx = U.mclamp(math.floor(pmx + ox * sdist + 0.5))
        local cy = U.mclamp(math.floor(pmy + oy * sdist + 0.5))
        -- Must be passable land
        local ctt = U.ttype(cx, cy)
        local cland = C.TERRAIN_COST_LAND[ctt] or 9999
        if cland < 9999 and not U.is_water(ctt) then
          -- Must have clear LOS to pill: Bresenham must NOT pass through wall tile
          local hits_wall = U.bresenham(cx, cy, pmx, pmy, function(lx, ly)
            if lx == wmx and ly == wmy then return true end
          end)
          -- Check for OTHER walls on path (exclude the wall we're building)
          local other_wall_hp = 0
          U.bresenham(cx, cy, pmx, pmy, function(lx, ly)
            if not (lx == wmx and ly == wmy) then
              local ltt = U.ttype(lx, ly)
              if ltt == C.T_BUILDING then other_wall_hp = other_wall_hp + C.WALL_HP_FULL end
              if ltt == C.T_HALFBUILD then other_wall_hp = other_wall_hp + C.WALL_HP_HALF end
            end
          end)
          if not hits_wall and other_wall_hp == 0 then
            -- Must be within shell range
            local cd = math.sqrt((cx - pmx) * (cx - pmx) + (cy - pmy) * (cy - pmy))
            if cd <= C.ATTACK_PILL_RANGE then
              smx = cx; smy = cy
              break
            end
          end
        end
      end
      if smx then break end
    end
    if not smx then goto next_angle end

    -- Prebuild position: outside pill range on the wall direction line
    local pbmx = math.floor(pmx + rx * C.WALL_SHIELD_PREBUILD_STANDOFF + 0.5)
    local pbmy = math.floor(pmy + ry * C.WALL_SHIELD_PREBUILD_STANDOFF + 0.5)
    pbmx = U.mclamp(pbmx); pbmy = U.mclamp(pbmy)
    local pbtt = U.ttype(pbmx, pbmy)
    local pbland = C.TERRAIN_COST_LAND[pbtt] or 9999
    if pbland >= 9999 or U.is_water(pbtt) then goto next_angle end

    -- Check crossfire from other hostile pills at standoff
    local crossfire = 0
    for _, pm in pairs(world.pills) do
      if (pm.mx ~= pmx or pm.my ~= pmy)
         and (pm.owner == "hostile" or pm.owner == "neutral")
         and pm.health > 0 then
        local d = U.rdist(smx, smy, pm.mx, pm.my)
        if d <= C.PILL_RANGE_MAP then
          crossfire = crossfire + 1
        end
      end
    end

    -- LGM reachability: can the LGM walk from prebuild to wall and back?
    local lgm_to_wall = cpf.lgm_travel_ticks_map(
      pbmx, pbmy, wmx, wmy, wmx, wmy,
      C.WALL_SHIELD_LGM_MAX_TICKS, C.WALL_SHIELD_LGM_STUCK_TICKS)
    if lgm_to_wall == -1 then goto next_angle end

    local lgm_return = cpf.lgm_travel_ticks_map(
      wmx, wmy, pbmx, pbmy, wmx, wmy,
      C.WALL_SHIELD_LGM_MAX_TICKS, C.WALL_SHIELD_LGM_STUCK_TICKS)
    if lgm_return == -1 then goto next_angle end

    local lgm_round_trip = lgm_to_wall + C.LGM_BUILD_TIME + lgm_return

    -- Approach cost
    local ammo = (info.shells or 0) + (info.mines or 0)
    local approach = cpf.estimate_cost(tmx, tmy, smx, smy, 0)

    -- Threat map: penalise standoff positions in high-threat areas (enemy
    -- tanks nearby, additional pill fire not captured by crossfire count).
    local ws_threat = threat.at(smx, smy) * 2

    -- Score: lower is better
    local score = approach + crossfire * 200 + math.abs(ang) * 50
                + lgm_round_trip * C.WALL_SHIELD_LGM_TRIP_WEIGHT
                + ws_threat
    candidates[#candidates + 1] = {
      wmx = wmx, wmy = wmy, smx = smx, smy = smy,
      pbmx = pbmx, pbmy = pbmy,
      score = score, ang = ang, crossfire = crossfire, lgm_trip = lgm_round_trip,
    }

    ::next_angle::
  end

  if #candidates == 0 then return nil end

  -- Pick best
  table.sort(candidates, function(a, b) return a.score < b.score end)
  local best = candidates[1]
  print(string.format(
    TAG .. " WALL-SHIELD PLAN: pill@(%d,%d) wall=(%d,%d) standoff=(%d,%d) prebuild=(%d,%d) score=%.0f crossfire=%d lgm_trip=%d",
    pmx, pmy, best.wmx, best.wmy, best.smx, best.smy,
    best.pbmx, best.pbmy, best.score, best.crossfire, best.lgm_trip))
  return best.wmx, best.wmy, best.smx, best.smy, best.pbmx, best.pbmy
end

-- Return cached or freshly computed standoff position for the given pill.
-- Invalidated when the pill target changes or every PILL_ATTACK_REPLAN_TICKS.
-- Also re-plans if the cached tile has become impassable (e.g. built over).
function M.get_standoff(world, info, pill_key, pill, state)
  local plan = state.pill_attack_plan
  local now  = state.tick or 0
  if plan and plan.pill_key == pill_key and now < plan.replan_at then
    -- Validate: cached tile must be passable dry land (not water, not a wall).
    -- TERRAIN_COST_LAND[T_RIVER] == -1 (dynamic sentinel) so we must test
    -- for water explicitly rather than relying on the cost threshold.
    local tt = U.ttype(plan.standoff_mx, plan.standoff_my)
    if not U.is_water(tt) then
      local lc = C.TERRAIN_COST_LAND[tt] or 9999
      if lc < 9999 then
        return plan.standoff_mx, plan.standoff_my
      end
    end
  end

  local smx, smy = M.pick_standoff(world, info, pill, state)
  state.pill_attack_plan = {
    pill_key    = pill_key,
    standoff_mx = smx,
    standoff_my = smy,
    replan_at   = now + C.PILL_ATTACK_REPLAN_TICKS,
  }
  return smx, smy
end

-- =========================================================================
-- Unified attack pill substate machine
-- =========================================================================
-- Substates: position → aim → engage → curve_away → (back to engage)
--            pill dies at any point → rush
--            armour critical → disengage
--
--
-- =========================================================================
-- M.evaluate_pill_difficulty(pill, world, detailed)
-- Scan the standoff circle around a pill and score how hard it is to attack.
-- Returns: best_score (lower=easier), spots (list of scored positions)
-- No pathfinding calls — only grid lookups, safe to call on all pills.
--
-- detailed=false (default): returns only best_score and minimal spots
--   (no maneuver_tiles, no cx/cy floats — lightweight for goal selection)
-- detailed=true: full data including maneuver_tiles and precise positions
--   (for visualization when actively attacking this pill)
-- =========================================================================

-- ── Precomputed ellipse stamps ──
--
-- For each scan angle, compute once: the list of integer (dx, dy) tile
-- offsets RELATIVE TO THE SPOT TILE that fall inside the maneuver
-- ellipse oriented at that angle. The runtime code iterates the stamp
-- directly instead of nested loops + tile_in_ellipse calls.
--
-- The ellipse geometry depends only on the angle (orientation) and
-- the standard radii (r_long = ATTACK_SAFE_RADIUS,
-- r_short = ATTACK_SAFE_RADIUS / 3) — same axes the inspector viz
-- uses to draw the outline.
-- The float center sub-tile offset varies per angle, so each stamp is
-- generated for that exact angle's spot center.
--
-- ELLIPSE_STAMPS_5DEG  — 72 stamps at 5° steps, used by the full
--                        plan_position scan (detailed=true case).
-- ELLIPSE_STAMPS_45DEG —  8 stamps at 45° steps, used by the quick
--                        per-candidate eval in goals.lua step_eval_queue.
local ELLIPSE_STAMPS_5DEG  = {}
local ELLIPSE_STAMPS_45DEG = {}
do
  local R       = C.ATTACK_PILL_STANDOFF
  -- r_long was hardcoded to 4 for years while the inspector viz drew
  -- the outline using ATTACK_SAFE_RADIUS; shrinking SAFE_RADIUS made
  -- the visible ellipse smaller but left the stamps the original
  -- size. Source both axes from the same constant so they track.
  local r_long  = C.ATTACK_SAFE_RADIUS
  local r_short = C.ATTACK_SAFE_RADIUS / 3.0
  local iter_r  = math.ceil(r_long) + 1

  local function build_stamp(deg)
    local rad = math.rad(deg)
    -- Spot center if pill is at (0, 0). pmx + 0.5 = 0.5, etc.
    local cx = 0.5 + math.sin(rad) * R
    local cy = 0.5 - math.cos(rad) * R
    local mx = math.floor(cx)
    local my = math.floor(cy)
    -- Orientation: unit vector from spot toward pill (0, 0).
    local edx = 0.5 - cx
    local edy = 0.5 - cy
    local elen = math.sqrt(edx * edx + edy * edy)
    if elen < 0.01 then edx, edy, elen = 0, -1, 1 end
    local ux, uy = edx / elen, edy / elen   -- radial (toward pill)
    local vx, vy = -uy, ux                  -- tangential

    -- 5 sample offsets (4 corners + center) — same as the original
    -- tile_in_ellipse so the stamp matches its result exactly.
    local sample_offsets = {
      {0,   0}, {1,   0}, {0,   1}, {1,   1}, {0.5, 0.5},
    }
    local function tile_in(sx, sy)
      for _, off in ipairs(sample_offsets) do
        local rel_x = (sx + off[1]) - cx
        local rel_y = (sy + off[2]) - cy
        local pu = rel_x * ux + rel_y * uy
        local pv = rel_x * vx + rel_y * vy
        if (pu * pu) / (r_long * r_long) + (pv * pv) / (r_short * r_short) <= 1.0 then
          return true
        end
      end
      return false
    end

    local stamp = {}
    for dy = -iter_r, iter_r do
      for dx = -iter_r, iter_r do
        local sx = mx + dx
        local sy = my + dy
        if tile_in(sx, sy) then
          -- key_offset = dy*256+dx so inner loops compute key as
          -- base_key + off.key_offset (one add, no mul, one table read).
          -- proj_ux/uy baked in so scan_a/b half-ellipse checks are free.
          stamp[#stamp + 1] = {
            dx = dx, dy = dy,
            key_offset = dy * 256 + dx,
            proj = dx * ux + dy * uy,
          }
        end
      end
    end
    return stamp
  end

  for deg = 0, 359, 5 do
    ELLIPSE_STAMPS_5DEG[deg] = build_stamp(deg)
  end
  for deg = 0, 359, 45 do
    ELLIPSE_STAMPS_45DEG[deg] = build_stamp(deg)
  end
end

-- =========================================================================
-- LOS stamps — precomputed per-angle lists of intermediate tiles that must
-- be clear (no wall, no pill) for a shot from the standoff spot to the
-- target pill to have line of sight.
--
-- Pill treated as at tile (0,0). Spot tile offset and intermediate tiles
-- are stored as (dx,dy) offsets from pill tile so the runtime check is
-- purely local table lookups: base_pill_key + off.key_offset.
--
-- 5 aim points per angle: tile center + 4 corners inset 1 gu from the
-- tile boundary (so corner shots don't clip the pixel edge).
-- =========================================================================
local LOS_STAMPS_5DEG = nil

do
  local LOS_CACHE_VERSION = string.format("R=%.4f", C.ATTACK_PILL_STANDOFF)

  -- DDA ray traversal in world units (256 per tile).
  -- Returns list of {dx,dy} tile offsets relative to pill tile (0,0).
  local function dda_tiles(wx0, wy0, wx1, wy1)
    local tx0, ty0 = wx0 / 256, wy0 / 256
    local tx1, ty1 = wx1 / 256, wy1 / 256
    local cx  = math.floor(tx0)
    local cy  = math.floor(ty0)
    local ex  = math.floor(tx1)
    local ey  = math.floor(ty1)
    local ddx = tx1 - tx0
    local ddy = ty1 - ty0
    local sx  = ddx > 0 and 1 or -1
    local sy  = ddy > 0 and 1 or -1
    local tmx = (ddx ~= 0) and (((ddx > 0 and cx + 1 or cx) - tx0) / ddx) or math.huge
    local tmy = (ddy ~= 0) and (((ddy > 0 and cy + 1 or cy) - ty0) / ddy) or math.huge
    local tdx = (ddx ~= 0) and math.abs(1 / ddx) or math.huge
    local tdy = (ddy ~= 0) and math.abs(1 / ddy) or math.huge
    local tiles = {}
    for _ = 1, 64 do
      tiles[#tiles + 1] = { dx = cx, dy = cy }
      if cx == ex and cy == ey then break end
      if tmx < tmy then cx = cx + sx; tmx = tmx + tdx
      else              cy = cy + sy; tmy = tmy + tdy end
    end
    return tiles
  end

  local function compute_los_stamps()
    local R = C.ATTACK_PILL_STANDOFF
    -- Aim points on the pill tile (world units, pill at tile 0,0).
    -- Corners inset 1 gu from tile boundary to avoid pixel-edge clips.
    local aim_wx = { 128,   1, 254,   1, 254 }
    local aim_wy = { 128,   1,   1, 254, 254 }
    local stamps = {}
    for deg = 0, 355, 5 do
      if deg % 100 == 0 and bt_yield then bt_yield() end
      local rad = math.rad(deg)
      local cx  = 0.5 + math.sin(rad) * R   -- spot center, tile units (pill at 0.5,0.5)
      local cy  = 0.5 - math.cos(rad) * R
      local smx = math.floor(cx)             -- spot tile offset from pill
      local smy = math.floor(cy)
      local spot_wx = smx * 256 + 128        -- spot tile center, world units
      local spot_wy = smy * 256 + 128
      local stamp = { spot_dx = smx, spot_dy = smy, aims = {} }
      for ai = 1, 5 do
        local ray = dda_tiles(spot_wx, spot_wy, aim_wx[ai], aim_wy[ai])
        local blocking = {}
        for _, t in ipairs(ray) do
          -- Exclude spot tile and pill tile — always present, never blocking.
          if not (t.dx == smx and t.dy == smy)
          and not (t.dx == 0   and t.dy == 0 ) then
            blocking[#blocking + 1] = {
              dx = t.dx, dy = t.dy,
              key_offset = t.dy * 256 + t.dx,
            }
          end
        end
        stamp.aims[ai] = blocking
      end
      stamps[deg] = stamp
    end
    return stamps
  end

  local function serialize_stamps(stamps)
    local out = { "-- LOS stamp cache. Do not edit.\n",
                  "-- version: ", LOS_CACHE_VERSION, "\n",
                  "return {\n" }
    for deg = 0, 355, 5 do
      local s = stamps[deg]
      out[#out+1] = string.format("[%d]={spot_dx=%d,spot_dy=%d,aims={\n",
                                   deg, s.spot_dx, s.spot_dy)
      for ai = 1, 5 do
        out[#out+1] = "{"
        for _, off in ipairs(s.aims[ai]) do
          out[#out+1] = string.format("{dx=%d,dy=%d,key_offset=%d},",
                                       off.dx, off.dy, off.key_offset)
        end
        out[#out+1] = "},\n"
      end
      -- close aims, then the [deg] entry (one brace here left the file
      -- unloadable, so every brain start computed the stamps again)
      out[#out+1] = "}},\n"
    end
    out[#out+1] = "}\n"
    return table.concat(out)
  end

  local function cache_path(for_save)
    -- A load reads the copy in the brain's own folder: an opt/ run reads
    -- opt/los_stamp_cache.lua, which is among the brain files a Bot Host
    -- checks before it runs the brain. (The copy in the folder above is
    -- left out of that check for an opt/ run, so it must not be loaded.)
    -- A save, debug mode only, goes to the source brain folder.
    local dir = _G.BRAIN_DIR or "."
    if for_save then dir = dir:gsub("[/\\]opt$", "") end
    return dir .. "/los_stamp_cache.lua"
  end

  local function try_load()
    local path = cache_path()
    local chunk, err = loadfile(path)
    if not chunk then return nil end
    local ok, data = pcall(chunk)
    if not ok or type(data) ~= "table" then return nil end
    -- Version check: re-read first line for the version comment.
    local f = io.open(path, "r")
    if not f then return nil end
    f:read("*l")  -- skip "-- LOS stamp cache" line
    local ver_line = f:read("*l") or ""
    f:close()
    if not ver_line:find(LOS_CACHE_VERSION, 1, true) then return nil end
    return data
  end

  local function try_save(stamps)
    -- Only persist the cache in debug mode. The committed los_stamp_cache.lua
    -- matches the shipped standoff radius, so production (winbolo.exe,
    -- BRAIN_DEBUG_MODE off) loads it and never reaches here. If a constant
    -- change ever invalidates the committed file, production still computes
    -- the stamps in memory above — it just won't write a file to disk.
    if not BRAIN_DEBUG_MODE then return end
    local path = cache_path(true)
    local f = io.open(path, "w")
    if not f then return end
    f:write(serialize_stamps(stamps))
    f:close()
    print("[attack] LOS stamp cache written to " .. path)
  end

  LOS_STAMPS_5DEG = try_load()
  if not LOS_STAMPS_5DEG then
    print("[attack] Computing LOS stamps...")
    LOS_STAMPS_5DEG = compute_los_stamps()
    try_save(LOS_STAMPS_5DEG)
  else
    print("[attack] LOS stamps loaded from cache.")
  end
end

-- Copy precomputed stamps into the C evaluate_pill_difficulty module, plus
-- every constant its sweep needs.  Nothing the C port scores is hardcoded in
-- C any more: the terrain ids, the passability rule, the score weights and
-- the five aim points all come from here, so a tuning change in
-- constants.lua reaches both implementations at once.  (The C file shipped a
-- terrain numbering that never matched the engine's -- it read GRASS and
-- FOREST as impassable and rejected nearly every standoff spot.)
if gh_attack then
  local _passable = {}
  for tt = 0, 15 do
    _passable[tt] = (((C.TERRAIN_COST_LAND[tt] or 9999) < 9999)
                     and not U.is_water(tt)) or false
  end
  gh_attack.init_stamps(LOS_STAMPS_5DEG, ELLIPSE_STAMPS_5DEG, {
    standoff       = C.ATTACK_PILL_STANDOFF,
    danger_hotspot = C.ATTACK_DANGER_HOTSPOT,
    inf_threshold  = C.PILL_TAKE_HOSTILE_INF_THRESHOLD,
    inf_mult       = C.PILL_TAKE_HOSTILE_INF_MULT,
    tree_penalty   = C.STANDOFF_SHOT_TREE_PENALTY or 8,
    t_building     = C.T_BUILDING,
    t_halfbuild    = C.T_HALFBUILD,
    t_forest       = C.T_FOREST,
    t_deepsea      = C.T_DEEPSEA,
    t_swamp        = C.T_SWAMP,
    t_river        = C.T_RIVER,
    t_pillbox      = C.T_PILLBOX,
    t_boat         = C.T_BOAT,      -- STANDOFF_NO_WATER (sweep arg 10)
    passable       = _passable,
    aim_offsets    = shield.AIM_OFFSETS_TILE_FIRE,
  })
  print("[attack] gh_attack C module initialized")
end

-- Module-level constants hoisted out of the per-angle loop.
-- sample_offsets and tile_in_ellipse are only used in the stamp fallback
-- path, but were previously allocated fresh every LOS-passing angle.
local _TILE_SAMPLE_OFFSETS = {
  {0, 0}, {1, 0}, {0, 1}, {1, 1}, {0.5, 0.5},
}
-- Slate order for two-pass spot selection: short-range before long-range.
local _SLATE_ORDER = { 0, 1, 2, 3 }

-- =========================================================================
-- plan_position chunked angle sweep — full 72-spot quality preserved at
-- every tier, just spread across more ticks at lower tiers via
-- pp_spread.  ONLY runs when attack_pill is the committed goal (no
-- background pre-caching for pills the bot may never attack).
--
-- Lifecycle for one committed pill take:
--   1. plan_position substate calls M.advance_pill_eval_chunk every
--      tick.
--   2. If a fresh cached result exists in state._pill_eval_cache[pid]
--      (TTL = 250 ticks / 5 s), the chunk call returns "cached" — no
--      work done, plan_position uses the cached spots.
--   3. Otherwise, M.evaluate_pill_difficulty processes one chunk
--      (ceil(72 / pp_spread) angles, at most PP_ANGLES_PER_TICK_CAP).
--      Progress lives in state._pill_eval_progress[pid].
--   4. When the cursor reaches 360 the sweep finalizes — result
--      stored at state._pill_eval_cache[pid], progress entry cleared.
--
-- With PP_ANGLES_PER_TICK_CAP = 12, tiers 10 (pp_spread 1) and 9
-- (pp_spread 6) both do 12 angles per tick: 6 ticks per sweep.
-- pp_spread = 12 (tier 8): 6 angles per tick, 12 ticks per sweep.
-- pp_spread = 50 (tier 1): ceil(72/50) = 2 angles per tick, 36 ticks
-- (~0.72 s) per sweep.
-- =========================================================================
local _PILL_EVAL_CACHE_TTL = 250  -- ticks (5 s @ 50 Hz)

-- Fresh accumulator for a chunked plan_position scan.  All inter-chunk
-- state (spots / all_valid / counters / timings) lives here so the
-- function body can read and write through one table reference.
function M.new_pill_eval_acc(detailed)
  return {
    spots      = detailed and {} or nil,
    all_valid  = {},
    best_score = math.huge,
    best_spot  = nil,
    -- Diagnostic counters (sub-µs to update; cumulative across chunks).
    _angles_total = 0, _angles_los = 0, _angles_pass = 0,
    _t_los        = 0, _t_scan_a   = 0, _t_scan_b    = 0,
    _t_prefetch_us = 0,
    _t_total_us    = 0,  -- summed across every chunk for the sweep
  }
end

-- Two-pass selection: 50-bucket the LOS-valid spots, pick the cheapest-
-- to-reach spot in the best bucket.  Plus the optimize.log diagnostic
-- line (kept from the legacy single-shot version, now emitted after
-- the full sweep completes — _t_*_us are cumulative across chunks).
function M.finalize_pill_eval(acc, tmx, tmy)
  local COST_INF = 1e29
  local best_score = acc.best_score
  local best_spot  = acc.best_spot
  local all_valid  = acc.all_valid

  if #all_valid > 0 then
    local min_score = math.huge
    for _, s in ipairs(all_valid) do
      if s.score < min_score then min_score = s.score end
    end
    local bucket_floor = math.floor(min_score / 50) * 50
    local bucket_ceil  = bucket_floor + 50

    local bucket = {}
    for _, s in ipairs(all_valid) do
      if s.score >= bucket_floor and s.score < bucket_ceil then
        bucket[#bucket + 1] = s
      end
    end

    local costs      = {}
    local slate_used = nil
    for _, sl in ipairs(_SLATE_ORDER) do
      local ok = true
      for i, s in ipairs(bucket) do
        local c = cpf.dijkstra_cost_at(sl, s.mx, s.my, 0)
        if c >= COST_INF then ok = false; break end
        costs[i] = c
      end
      if ok then slate_used = sl; break end
    end

    if not slate_used and tmx then
      for i, s in ipairs(bucket) do
        costs[i] = cpf.estimate_cost(tmx, tmy, s.mx, s.my, 0)
      end
    end

    local best_dij = math.huge
    for i, s in ipairs(bucket) do
      local dij = costs[i] or math.huge
      if s.spot then s.spot.in_bucket = true; s.spot._dij = dij end
      if dij < best_dij then
        best_dij   = dij
        best_spot  = s
        best_score = s.score
      end
    end
  end

  acc.best_score = best_score
  acc.best_spot  = best_spot

  -- Cumulative diagnostic emit (only on full-sweep finalize).  Skip
  -- noise from sub-millisecond cheap cache-tier evals.
  if BRAIN_PROFILE_LOG and (acc._t_total_us or 0) > 1000 then
    local _pf = acc._t_prefetch_us or 0
    local _t_other = acc._t_total_us - acc._t_los - acc._t_scan_a - acc._t_scan_b - _pf
    opt.append("optimize.log", string.format(
      "  [diag] pill_eval total=%.2f prefetch=%.2f los=%.2f scan_a=%.2f scan_b=%.2f other=%.2f angles=%d/%d/%d",
      acc._t_total_us / 1000, _pf / 1000, acc._t_los / 1000, acc._t_scan_a / 1000,
      acc._t_scan_b / 1000, _t_other / 1000,
      acc._angles_pass, acc._angles_los, acc._angles_total))
  end

  return best_score, acc.spots, best_spot
end

-- (The chunked scan body itself is M.evaluate_pill_difficulty below.
-- It accepts optional start_deg/end_deg/acc args; when acc is nil it
-- runs the full 0..359 sweep in one shot and finalizes — back-compat
-- with the legacy single-shot signature.)

-- Advance one pill's chunked sweep by one chunk.  Called every tick
-- by plan_position substate while attack_pill is committed.
--
-- Returns "cached" when a fresh result already exists (no work done),
-- "in_progress" when the sweep advanced but isn't done yet, "done"
-- when the final chunk just landed (caller can read
-- state._pill_eval_cache[pid].spots).
-- Is this pill's angle sweep currently abandoned (budget-killed too many
-- times)? Read by plan_position and by goals.eval_attack_pill's candidate
-- filter so pick_goal can't re-adopt the take we just gave up on.
-- C.ORDER_BEATS_SELF_ABANDON: true while this bot holds a PERSON's
-- attack_pill order (state._order, not a scenario hint) on pill `pid`.
function M.order_beats_abandon(state, pid)
  if not C.ORDER_BEATS_SELF_ABANDON or pid == nil then return false end
  local o = state and state._order
  return (o ~= nil and o.kind == "attack_pill" and o.tid == pid
          and o.sender ~= 255) and true or false
end

-- C.ORDER_OBEY_NOW: a person ordered this take, so the armour floors do not
-- drop it.  ARMOUR_CRITICAL still pauses the order (goals.order_usable).
function M.order_waives_floor(state, goal)
  local o = state and state._order
  return (C.ORDER_OBEY_NOW and o ~= nil and goal ~= nil and o.kind == "attack_pill"
          and o.tid ~= nil and o.tid == goal.target_id and o.sender ~= 255) and true or false
end

function M.pp_blacklisted(state, pid, now)
  local bl = state and state._pp_blacklist
  if not bl or pid == nil then return false end
  local untl = bl[pid]
  if not untl then return false end
  now = now or (state.tick or 0)
  if untl > now then
    -- C.ORDER_BEATS_SELF_ABANDON: the bot's own give-up does not block a
    -- person's order on this pill. A tick-budget sweep kill still does.
    local budget = state._pp_blacklist_budget and state._pp_blacklist_budget[pid]
    if not budget and M.order_beats_abandon(state, pid) then
      if state._oba_log ~= pid then
        state._oba_log = pid
        print2(string.format("ORDER_BEATS_ABANDON t=%d pill#%s blacklist until t=%d ignored: a person's order",
          now, tostring(pid), untl))
      end
      return false
    end
    return true
  end
  bl[pid] = nil
  if state._pp_blacklist_budget then state._pp_blacklist_budget[pid] = nil end
  return false
end

function M.advance_pill_eval_chunk(state, world, info, tmx, tmy, pid, pill)
  if state == nil or pill == nil or pid == nil or pid < 0 then
    return "cached"
  end
  state._pill_eval_cache    = state._pill_eval_cache    or {}
  state._pill_eval_progress = state._pill_eval_progress or {}
  local now = state.tick or 0
  if M.pp_blacklisted(state, pid, now) then return "blacklisted" end
  local sweep = state._pill_eval_progress[pid]
  -- "done" lingers up to 50 ticks (1 s) so the visualizer can show the
  -- completed bar; after that, drop it and let the cache TTL govern.
  if sweep and sweep.done_tick and (now - sweep.done_tick) > 50 then
    state._pill_eval_progress[pid] = nil
    sweep = nil
  end
  local cached = state._pill_eval_cache[pid]
  if cached and (now - cached.tick) <= _PILL_EVAL_CACHE_TTL
     and (not sweep or sweep.done_tick) then
    return "cached"
  end
  if not sweep then
    sweep = {
      acc        = M.new_pill_eval_acc(true),
      deg_cursor = 0,
      start_tick = now,
      mx         = pill.mx,
      my         = pill.my,
    }
    state._pill_eval_progress[pid] = sweep
  end
  local spread = (state._capacity and state._capacity.pp_spread) or 1
  if spread < 1 then spread = 1 end
  local angles_per_tick = math.ceil(72 / spread)
  -- Never schedule a chunk that can't fit the per-tick budget: deg_cursor only
  -- advances AFTER the call returns, so a chunk killed mid-call makes zero
  -- progress and the identical call re-runs next tick — forever. Tier 10 asked
  -- for all 72 angles (~9 ms) in one call; capped it takes 6 ticks per sweep.
  local cap = C.PP_ANGLES_PER_TICK_CAP or 12
  if angles_per_tick > cap then angles_per_tick = cap end
  local end_deg = sweep.deg_cursor + (angles_per_tick - 1) * 5
  if end_deg > 355 then end_deg = 355 end
  -- Budget-kill escape hatch (mirrors the shield-scan blacklist in
  -- plan_position): a kill unwinds the whole think, so nothing after the call
  -- runs — the only way to notice repeated kills is a marker written BEFORE it.
  -- Keyed on pid + cursor, so it counts kills on THE SAME chunk; a completed
  -- chunk clears it. After PP_CHUNK_KILL_TRIES the sweep is unfittable at any
  -- cursor we can reach, so abandon it and hold the pill off the pool.
  local att = state._pp_chunk_attempt
  if att and (att.pid ~= pid or att.deg ~= sweep.deg_cursor
              or (now - (att.tick or 0)) > (C.PP_CHUNK_ATTEMPT_TTL or 250)) then
    att = nil
    state._pp_chunk_attempt = nil
  end
  if att and (att.count or 0) >= (C.PP_CHUNK_KILL_TRIES or 3) then
    local until_t = now + (C.PP_BLACKLIST_TICKS or 500)
    state._pp_blacklist = state._pp_blacklist or {}
    state._pp_blacklist[pid] = until_t
    state._pp_blacklist_budget = state._pp_blacklist_budget or {}
    state._pp_blacklist_budget[pid] = true
    state._pill_eval_progress[pid] = nil
    state._pp_chunk_attempt = nil
    print2(string.format(
      "PP_BLACKLIST t=%d pill#%s@(%d,%d) deg=%d killed %d× by the tick budget -- sweep abandoned, pill off the pool until t=%d",
      now, tostring(pid), pill.mx or -1, pill.my or -1, sweep.deg_cursor,
      att.count, until_t))
    return "blacklisted"
  end
  if att then
    att.count = (att.count or 0) + 1
    att.tick  = now
  else
    state._pp_chunk_attempt = { pid = pid, deg = sweep.deg_cursor, count = 1, tick = now }
  end
  M.evaluate_pill_difficulty(pill, world, true, nil, state.phase, state, tmx, tmy,
                              sweep.deg_cursor, end_deg, sweep.acc)
  state._pp_chunk_attempt = nil   -- returned normally: this chunk was not killed
  sweep.deg_cursor = end_deg + 5
  if sweep.deg_cursor > 355 then
    local best_score, spots, best_spot = M.finalize_pill_eval(sweep.acc, tmx, tmy)
    if best_spot == nil and C.ATTACK_PILL_WALL_FALLBACK and not sweep.acc.walls then
      -- No spot has a line that misses every wall: sweep the ring again with
      -- built walls counted as shells to spend (the wall pass).
      sweep.acc = M.new_pill_eval_acc(true)
      sweep.acc.walls = true
      sweep.deg_cursor = 0
      return "in_progress"
    end
    state._pill_eval_cache[pid] = {
      tick = now, best_score = best_score, spots = spots, best_spot = best_spot,
    }
    sweep.done_tick = now
    return "done"
  end
  return "in_progress"
end

-- Drop cache + in-progress entries for pills that are no longer
-- attackable (destroyed, picked up, captured friendly, etc.).  Called
-- once per tick from the main brain loop so dead entries don't leak
-- across goal switches.
function M.purge_dead_pill_eval_entries(state, world)
  if state == nil or world == nil or world.pills == nil then return end
  local pills = world.pills
  if state._pill_eval_cache then
    for pid, _ in pairs(state._pill_eval_cache) do
      local p = pills[pid]
      if not p or not p.health or p.health <= 0
         or (p.owner ~= "hostile" and p.owner ~= "neutral") then
        state._pill_eval_cache[pid] = nil
      end
    end
  end
  if state._pill_eval_progress then
    for pid, _ in pairs(state._pill_eval_progress) do
      local p = pills[pid]
      if not p or not p.health or p.health <= 0
         or (p.owner ~= "hostile" and p.owner ~= "neutral") then
        state._pill_eval_progress[pid] = nil
      end
    end
  end
  -- Sweep-abandon blacklist: drop expired entries and any pill that stopped
  -- being an attack target, so the map can't grow across a long game.
  if state._pp_blacklist then
    local now = state.tick or 0
    for pid, untl in pairs(state._pp_blacklist) do
      local p = pills[pid]
      if untl <= now or not p or not p.health or p.health <= 0
         or (p.owner ~= "hostile" and p.owner ~= "neutral") then
        state._pp_blacklist[pid] = nil
      end
    end
  end
end

-- Draw a small progress bar above the pill currently being eval'd.
-- Only one sweep is ever in flight (plan_position drives one pill at
-- a time), so this is a single label/bar — not a per-pill swarm.
function M.draw_pill_eval_progress(viz, state)
  if not BRAIN_DEBUG_MODE then return end
  if not viz or not viz.is_on or not viz.is_on("pill_eval_progress") then return end
  if not state._pill_eval_progress then return end
  local now = state.tick or 0
  for _, sweep in pairs(state._pill_eval_progress) do
    if sweep.mx and sweep.my then
      local px, py = sweep.mx + 0.5, sweep.my + 0.5
      local angles_done = math.min(72, sweep.deg_cursor / 5)
      local total_ticks = (sweep.done_tick or now) - (sweep.start_tick or now)
      local done = sweep.done_tick ~= nil
      local label
      if done then
        label = string.format("eval done 72/72 (%dt)", total_ticks)
      else
        label = string.format("eval %d/72 (%dt)", angles_done, total_ticks)
      end
      local r, g, b = 180, 220, 255
      if done then r, g, b = 140, 240, 160 end
      viz.text("pill_eval_progress", px, py - 1.4, label,
               "center", r, g, b, 230, 0.4)
      local bar_w, bar_h = 2.0, 0.18
      local bar_x0 = px - bar_w / 2
      local bar_y0 = py - 1.05
      local frac = angles_done / 72
      viz.rect("pill_eval_progress", bar_x0, bar_y0,
               bar_x0 + bar_w, bar_y0 + bar_h, 60, 60, 60, 200)
      viz.rect("pill_eval_progress", bar_x0, bar_y0,
               bar_x0 + bar_w * frac, bar_y0 + bar_h, r, g, b, 220)
    end
  end
end

-- Always-on multiline label above the tank showing the current state of
-- each plan_position gate (chunk → spots → greens → best → shield).
-- Gives an at-a-glance read of which stage the pipeline reached and
-- which one failed, without scrolling stdout.
function M.draw_plan_trace(viz, state, info)
  if not BRAIN_DEBUG_MODE then return end
  if not viz or not viz.is_on or not viz.is_on("plan_trace") then return end
  local t = state._plan_trace
  if not t then return end
  if not info or not info.tankx then return end
  local tx = (bit.rshift(info.tankx, 8)) + 0.5
  local ty = (bit.rshift(info.tanky, 8)) + 0.5

  local goal = state.goal or {}
  local age = (state.tick or 0) - (t.tick or 0)
  local function push(lines, txt) lines[#lines + 1] = txt end
  local lines = {}
  push(lines, string.format("plan_trace  goal=%s sub=%s  age=%dt",
                            tostring(goal.kind), tostring(goal.substate), age))
  push(lines, string.format("  pill: pid=%s pmxy=(%s,%s)",
                            tostring(t.pid), tostring(t.pmx), tostring(t.pmy)))
  push(lines, string.format("  chunk: status=%s deg=%s",
                            tostring(t.chunk_status), tostring(t.chunk_deg or "--")))
  if t.spots_n then
    push(lines, string.format("  spots: n=%d los=%d", t.spots_n, t.spots_los or 0))
  else
    push(lines, "  spots: (none — chunk not done)")
  end
  if t.influence_err then
    push(lines, "  INFLUENCE PASS CRASHED:")
    local n = 0
    for line in tostring(t.influence_err):gmatch("[^\n]+") do
      push(lines, "    " .. line); n = n + 1; if n >= 3 then break end
    end
    push(lines, string.format("    spot1: mx=%s my=%s",
                              tostring(t.spot1_mx), tostring(t.spot1_my)))
  elseif t.spots_n and not t.passed_influence then
    push(lines, "  HALT after spots, before influence pass")
  elseif t.passed_influence and t.passed_collect == nil then
    push(lines, "  HALT in influence pass")
  elseif t.passed_collect ~= nil and t.passed_fallback == nil then
    push(lines, string.format("  HALT between collect=%d and fallback", t.passed_collect))
  elseif t.passed_fallback ~= nil and t.greens_n == nil then
    push(lines, string.format("  HALT after fallback=%d, before best", t.passed_fallback))
  end
  if t.greens_n then
    push(lines, string.format("  greens: n=%d  best=(%s,%s) score=%s",
                              t.greens_n,
                              tostring(t.best_mx or "--"), tostring(t.best_my or "--"),
                              t.best_score and string.format("%.1f", t.best_score) or "--"))
  end
  if t.no_best_fallback then
    push(lines, "  best: NONE -- fell to pick_standoff (no shield.scan)")
  end
  if t.shield_blacklisted then
    push(lines, "  shield: BLACKLISTED -- scan budget-killed repeatedly; shieldless plan")
  elseif t.shield_err then
    push(lines, "  shield: CRASHED")
    -- Print first 3 lines of the traceback (err msg + first 2 frames).
    local first_lines = {}
    for line in tostring(t.shield_err):gmatch("[^\n]+") do
      first_lines[#first_lines + 1] = line
      if #first_lines >= 3 then break end
    end
    for _, l in ipairs(first_lines) do push(lines, "    " .. l) end
    push(lines, "    args: " .. (t.shield_args or "?"))
  elseif t.shield_ran then
    local nb = t.shield_no_builder and " no_builder" or ""
    if t.shield_best_score then
      push(lines, string.format("  shield[%s]: cands=%d best=%.1f aim=%s%s",
                                t.shield_path or "?", t.shield_cands_n or 0,
                                t.shield_best_score,
                                tostring(t.shield_best_aim_idx), nb))
      push(lines, string.format("    actual=%d potential=%d  (a=%s p=%s n=%s)",
                                t.shield_actual_n or 0, t.shield_pots_n or 0,
                                t.shield_score_act and string.format("%.0f", t.shield_score_act) or "?",
                                t.shield_score_pot and string.format("%.0f", t.shield_score_pot) or "?",
                                t.shield_score_nb  and string.format("%.0f", t.shield_score_nb)  or "?"))
    else
      push(lines, string.format("  shield[%s]: cands=%d best=NONE%s -- PPT demoted",
                                t.shield_path or "?", t.shield_cands_n or 0, nb))
    end
  elseif t.about_to_shield_scan then
    push(lines, "  HALT INSIDE shield.scan -- crashed")
    push(lines, "  args: " .. (t.shield_args or "?"))
  elseif t.greens_n and (t.greens_n == 0 or not t.best_mx) then
    push(lines, "  shield: (skipped — no best)")
  elseif t.greens_n and t.best_mx then
    push(lines, "  HALT between greens and shield.scan")
  end

  local y = ty - 2.8
  for _, line in ipairs(lines) do
    viz.text("plan_trace", tx + 1.2, y, line,
             "left", 240, 240, 200, 230, 0.42)
    y = y + 0.36
  end
end

-- ── Per-spot clear-aim test ──────────────────────────────────────────────
-- Which point on the target pill can THIS standoff spot actually hit?
--
-- Walks the same five aim points the shielded PPT scan fires at (pill centre
-- plus the four corners — shield.AIM_OFFSETS_TILE_FIRE, one table so planner,
-- commander and soldier all aim at the same sub-tile points) and simulates the
-- real shell from the spot's precise position to each one. Every line comes
-- back as one of three things:
--   CLEAR       shell reaches the pill tile with nothing in between
--   TREES_ONLY  only forest in the way — we can shoot the trees down first
--   BLOCKED     a live deployed pill of ANY owner, a base that stops the shell
--               (U.base_stops_tank_shell), or a
--               built wall / half-wall stops the shell, or it never gets there
-- A wall counts as BLOCKED even though we could shell it down: the planner has
-- a whole circle of angles to choose from, so there is no reason to take a line
-- that costs five shells before the pill takes one.
--
-- Order of preference: a CLEAR centre (simplest aim, and the cheapest answer —
-- one simulation and we are done, which is the common case), then a CLEAR
-- corner, then the TREES_ONLY line with the fewest trees.
--
-- Why this exists: 20260831_173448 bot2 — a blitz spot at (133,141) on pill
-- (124,139) was accepted with our OWN pill #6 at (126,139) straight down the
-- middle, the charge aimed at the centre, and the take died one tick after GO.
-- 20260831_222819 bot2 — 467 blocked GOs in a row, re-picking the same spot
-- every time. Rejecting the spot outright (see the caller) stops both.
--
-- Returns aim_idx, aim_wx, aim_wy (world units), aim_trees — or nil when every
-- aim point is blocked, and the caller must drop the spot.

-- C.BLOCKER_MIN_LANE_BRAD: is the clear lane from (ox,oy) to the aim point
-- (awx,awy) (all world units) at least min_brad wide on both sides of the aim
-- angle? A gun angle is clear when spot_margin's shell test
-- (SM.angle_line_trees: the same blockers as aim_line_trees) reaches the pill.
-- Samples every 1/16 brad out to min_brad each side (aim_lane.wide_enough).
-- Returns (ok, left, right, aim_angle).
function M.aim_lane_wide(ox, oy, pmx, pmy, world, awx, awy, min_brad)
  local omx, omy = bit.rshift(ox, 8), bit.rshift(oy, 8)
  local a0 = U.aim_at_f(ox / 256.0, oy / 256.0, awx / 256.0, awy / 256.0) % 256
  local ok, left, right = require("aim_lane").wide_enough(function(a)
    return SM.angle_line_trees(ox, oy, omx, omy, pmx, pmy, world, a) ~= nil
  end, a0, min_brad)
  return ok, left, right, a0
end

-- One aim point, one shell simulation. Returns the forest-tile count on the
-- line (0 = perfectly clear) plus the aim point in world units, or nil when the
-- line is BLOCKED / never reaches the pill.
--
-- Split out of spot_clear_aim (below) as a plain module-level local rather than
-- a closure so the per-spot scan, which calls this five times per candidate,
-- allocates nothing extra.
-- (The body now lives in spot_margin.lua, unchanged, so squad.lua's arbiter
-- can share it. Called with no wallset it behaves exactly as before.)
local aim_line_trees = SM.aim_line_trees

-- Same test, from an arbitrary ORIGIN in world units (not just a planned
-- standoff tile). This is the shared "which point on this pill can I hit from
-- HERE?" primitive: the spot scan asks it about a candidate tile, and the
-- blocked-line ladder (try_reaim, below) asks it about the tank's live position
-- when a firing site finds its current line blocked. One implementation so the
-- planner and the fire-time re-aim never disagree about what is shootable.
--
-- prefer_idx (optional): try this aim point FIRST and return it the moment it
-- comes back clear, even if another point has fewer trees. Callers pass the aim
-- the take is already committed to, so a line that is still fine does not get
-- swapped out from under a gun that is halfway through turning onto it.
--
-- min_lane (optional, brad): also require the clear lane around the aim to be
-- at least this wide on both sides (C.BLOCKER_MIN_LANE_BRAD, M.aim_lane_wide).
-- An aim with a narrower lane counts as blocked. nil or 0 = the old test.
local function clear_aim_from_world(ox, oy, pmx, pmy, world, prefer_idx, min_lane)
  local omx, omy = bit.rshift(ox, 8), bit.rshift(oy, 8)
  local function line(i)
    local trees, awx, awy = aim_line_trees(ox, oy, omx, omy, pmx, pmy, world, i)
    if trees and min_lane and min_lane > 0
       and not M.aim_lane_wide(ox, oy, pmx, pmy, world, awx, awy, min_lane) then
      return nil
    end
    return trees, awx, awy
  end
  if prefer_idx and shield.AIM_OFFSETS_TILE_FIRE9[prefer_idx] then
    local trees, awx, awy = line(prefer_idx)
    if trees then return prefer_idx, awx, awy, trees end
  end
  local best_i, best_trees, best_wx, best_wy = nil, nil, nil, nil
  for i = 1, 5 do
    if i ~= prefer_idx then
      local trees, awx, awy = line(i)
      if trees then
        if i == 1 and trees == 0 then
          return 1, awx, awy, 0            -- clear centre: one simulation, done
        end
        if best_trees == nil or trees < best_trees then
          best_i, best_trees, best_wx, best_wy = i, trees, awx, awy
          if trees == 0 then break end     -- clear corner: nothing beats it
        end
      end
    end
  end
  if not best_i then return nil end
  return best_i, best_wx, best_wy, best_trees
end

M._clear_aim_from_world = clear_aim_from_world   -- unit tests

-- The spot sweep in plan_position. C.BLOCKER_MIN_LANE_BRAD > 0 also asks for
-- a clear lane that wide around the aim (0 = the old test).
local function spot_clear_aim(sfx, sfy, pmx, pmy, world)
  return clear_aim_from_world(math.floor(sfx * 256 + 0.5),
                              math.floor(sfy * 256 + 0.5),
                              pmx, pmy, world, nil, C.BLOCKER_MIN_LANE_BRAD or 0)
end

-- ── Blocked-line ladder ──────────────────────────────────────────────────
-- Every site that is about to fire tests its shot line first, and every one of
-- them used to bin the WHOLE take the moment something impassable was on it.
-- loss_b6 bot3 t=9483: the blitz COMMANDER had just broadcast GO, was still 8
-- tiles short of its standoff on pill #14 at (129,130), and a second pill at
-- (130,131) — diagonally in front of the target — crossed the live gun line for
-- one tick. CHARGE_ABORT_OBSTACLE dropped the take and the soldier charged in
-- alone. Two things were wrong: we asked the question before arriving, and a
-- "no" meant giving up rather than aiming somewhere else on the same pill.
--
-- The ladder that replaces it, used at every blocked-line site:
--   0. (charge only) do not even ask until the tank is AT its standoff — a line
--      that is bad while driving in usually clears itself on arrival.
--   1. try_reaim: try the other aim points on the pill (centre + four corners)
--      from where we actually are. A different corner is very often clear when
--      the centre is not, and swapping the aim keeps the take alive with no
--      repositioning at all.
--   2. blocked_line_replan: only when NO aim point works, ban this approach
--      angle and go back to plan_position for a different SPOT. Give the take
--      up only after SANITY_PILL_REPLANS_MAX spots have failed.

-- Write one aim point onto the goal in every representation the pipeline reads.
-- Steering's PPT substates (in_range_aim / shoot_pill) read aim_mx/aim_my, while
-- charge / aim / engage read aim_wx/aim_wy through planned_aim_tile — set only
-- half and the gun keeps turning onto the line we just rejected.
local function set_goal_aim(goal, pmx, pmy, idx, awx, awy)
  local off = shield.fire_aim(idx)
  goal.aim_idx = idx
  goal.aim_wx  = awx
  goal.aim_wy  = awy
  goal.aim_mx  = pmx + off[1]
  goal.aim_my  = pmy + off[2]
end
-- For pt2_attack.chain_next (pill take v2 chains), which re-aims at the next
-- chain pill from the same spot.
M._clear_aim_from_world = clear_aim_from_world
M._set_goal_aim         = set_goal_aim

-- Step 1. Returns:
--   "ok"      a clear aim was found (already written onto the goal) — carry on
--   "wait"    we searched too recently — carry on, do NOT abort or re-search
--   "blocked" nothing on this pill is shootable from here — caller runs step 2
-- (ox,oy) is the origin in WORLD units: the tank's live position for the sites
-- that are already at their firing position, the planned standoff for the
-- standoff sanity check. `tag` names the site and keys the rate limiter.
local function try_reaim(state, goal, world, ox, oy, pmx, pmy, now, tag, obstacle)
  -- Rate limit: the search is five shell simulations, and right after a
  -- successful re-aim the gun still needs a few ticks to swing onto the new
  -- corner — so the live line reads blocked again next tick. Hold instead of
  -- re-searching (or aborting) every tick.
  local key  = "_reaim_tick_" .. tag
  local last = goal[key]
  if last and (now - last) < (C.BLOCKED_AIM_RETRY_TICKS or 10) then return "wait" end
  goal[key] = now
  local cur  = goal.aim_idx
  local from = (cur and (shield.AIM_NAMES[cur] or tostring(cur))) or "planned"
  local idx, awx, awy, trees = clear_aim_from_world(ox, oy, pmx, pmy, world, cur)
  if not idx then return "blocked" end
  set_goal_aim(goal, pmx, pmy, idx, awx, awy)
  -- Keep the shield scan's own choice in step. On a PPT take the wall list is
  -- w.aims[best_aim_idx].potential_blockers, so leaving best_aim_idx on the old
  -- corner would build the shield around a lane we no longer fire down (and
  -- standoff_shot_obstacle's fallback would still test the old line). Only when
  -- the scan actually evaluated this aim — otherwise leave it alone.
  local w = goal._shield_scan and goal._shield_scan.best
  if w and w.aims and w.aims[idx] then w.best_aim_idx = idx end
  print2(string.format("%s_REAIM t=%d pill=(%d,%d) from=%s to=%s(%d) trees=%d obstacle=%s",
    tag, now, pmx, pmy, from, shield.AIM_NAMES[idx] or tostring(idx), idx,
    trees or 0, tostring(obstacle)))
  return "ok"
end

-- C.CHARGE_LEEWAY (2026-11-03): where the charge will stop. The charge
-- steering (steering.lua, non-PPT stop decision) brakes when the predicted
-- brake-now stop (cpf.predict_stop) comes within the engage distance of the
-- pill: the charge spot's distance, or CHARGE_SUICIDE_STANDOFF for an ammo
-- starved tank. So:
--   * the brake-now stop is already inside that distance: it stops there
--     ("brake");
--   * else it stops where its travel line first comes to that distance
--     ("ring"). The engine moves a tank in 16 directions only (dir16), so
--     the travel line is dir16 of the facing, not the facing itself;
--   * the travel line never comes that close: the brake-now stop ("brake").
-- Returns (wx, wy, how) in world units.
function M.charge_stop_point(state, goal, info, pmx, pmy)
  local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  local tcap = (C.TERRAIN_SPEED and C.TERRAIN_SPEED[U.ttype(tmx, tmy)]) or 16
  local ang_f = info.tank_angle or info.direction or 0
  local psx, psy = cpf.predict_stop(info.tankx, info.tanky, ang_f,
                                    (info.speed or 0) / 4, tcap)
  if not psx then return info.tankx, info.tanky, "here" end
  local pwx, pwy = U.m2w(pmx), U.m2w(pmy)
  local sfx = goal.standoff_fx or (pmx + 0.5)
  local sfy = goal.standoff_fy or (pmy + 0.5)
  local R
  if state and state.ammo_deprived == true then
    R = (C.CHARGE_SUICIDE_STANDOFF or 1.5) * 256
  else
    R = U.wdist(math.floor(sfx * 256 + 0.5), math.floor(sfy * 256 + 0.5), pwx, pwy)
  end
  if U.wdist(psx, psy, pwx, pwy) <= R then return psx, psy, "brake" end
  local a = M._dir16(ang_f) * C.TWO_PI / 256   -- dir16 is defined further down
  local ux, uy = math.sin(a), -math.cos(a)
  local wx, wy = info.tankx - pwx, info.tanky - pwy
  local b = wx * ux + wy * uy
  local disc = b * b - (wx * wx + wy * wy - R * R)
  if disc >= 0 then
    local d = -b - math.sqrt(disc)
    if d >= 0 then
      return math.floor(info.tankx + d * ux + 0.5),
             math.floor(info.tanky + d * uy + 0.5), "ring"
    end
  end
  return psx, psy, "brake"
end

-- C.CHARGE_LEEWAY: the charge's step 1, in place of try_reaim. Andrew's rule:
-- the take is fine as long as ONE aim on the pill (centre or a corner) hits it
-- clear from where the tank will be. The 5 aims are tested from the stop
-- point (M.charge_stop_point) while the tank moves, else from where it
-- stands. Each aim is "clear", "blocked" (wall, base or pill in the way) or
-- "short" (the shell dies before the pill with nothing in the way); from the
-- live position a moving tank's lines often fall short, and that is no
-- reason to give the spot up. Same rate limit and site key as try_reaim.
-- Returns:
--   "ok"      an aim is clear (written onto the goal) -- keep charging
--   "wait"    tested too recently -- keep charging
--   "go_on"   no aim clear yet, but not at the spot -- keep charging
--   "blocked" at the spot and no aim clear -- caller bans and replans
local function charge_leeway(state, goal, world, info, pmx, pmy, now, at_spot, obstacle)
  local key  = "_reaim_tick_CHARGE"
  local last = goal[key]
  if last and (now - last) < (C.BLOCKED_AIM_RETRY_TICKS or 10) then return "wait" end
  goal[key] = now
  local moving = (info.speed or 0) > 1
  local ox, oy, how = info.tankx, info.tanky, "stopped"
  if moving then ox, oy, how = M.charge_stop_point(state, goal, info, pmx, pmy) end
  local omx, omy = bit.rshift(ox, 8), bit.rshift(oy, 8)
  local cur = goal.aim_idx
  local cls, trs, wxs, wys = {}, {}, {}, {}
  local pick = nil
  for i = 1, 5 do
    cls[i], trs[i], wxs[i], wys[i] = SM.aim_line_class(ox, oy, omx, omy, pmx, pmy, world, i)
    if cls[i] == "clear" and (pick == nil or trs[i] < trs[pick]) then pick = i end
  end
  if cur and cls[cur] == "clear" then pick = cur end
  local decision
  if pick then
    decision = (pick == cur) and "keep" or "switch"
    if pick ~= cur then
      set_goal_aim(goal, pmx, pmy, pick, wxs[pick], wys[pick])
      local w = goal._shield_scan and goal._shield_scan.best
      if w and w.aims and w.aims[pick] then w.best_aim_idx = pick end
    end
  elseif at_spot then
    decision = "ban"
  else
    decision = "go_on"
  end
  if BRAIN_DEBUG_MODE then
    local parts = {}
    for i = 1, 5 do
      parts[i] = string.format("%s=%s%s", shield.AIM_NAMES[i] or tostring(i), cls[i],
        trs[i] and ("/" .. trs[i]) or "")
    end
    print2(string.format("CHARGE_LEEWAY t=%d pill=(%d,%d) tank=(%.3f,%.3f) spd=%d stop=(%.3f,%.3f) how=%s at_spot=%s obstacle=%s aims=[%s] from=%s chosen=%s decision=%s",
      now, pmx, pmy, info.tankx / 256.0, info.tanky / 256.0, info.speed or 0,
      ox / 256.0, oy / 256.0, how, tostring(at_spot), tostring(obstacle),
      table.concat(parts, " "),
      cur and (shield.AIM_NAMES[cur] or tostring(cur)) or "planned",
      pick and (shield.AIM_NAMES[pick] or tostring(pick)) or "none", decision))
  end
  if pick then return "ok" end
  if at_spot then return "blocked" end
  return "go_on"
end
M._charge_leeway = charge_leeway   -- unit tests

-- Step 2. Count this SPOT as tried, ban the approach angle (the blocker is a
-- pill — it will not move, so replanning onto the same line just loops) and
-- reset to plan_position for a fresh spot. _sanity_pill_replans is the one
-- SHARED counter for the whole take (the standoff sanity check, the blitz GO
-- gate, charge and shoot_pill all bump it) so "spots tried" is a single number
-- instead of one per site.
-- Returns (abandon, banned_bucket, tries). When abandon is true the pill has
-- already been blacklisted and the caller must clear the goal and return.
--
-- The reset set itself lives in reset_to_plan_position so the one site that
-- replans WITHOUT counting a spot against the take (the standoff sanity check's
-- 2+-walls reason, which has always just re-planned) uses exactly the same list.
local function reset_to_plan_position(state, goal)
  goal.substate                 = "plan_position"
  goal.scan_spots               = nil
  goal._shield_scan             = nil
  -- Also clear the DEFERRED scan flag: left set, the next plan_position would
  -- take the "scan already pending" branch instead of re-deciding it for the
  -- spot it is about to pick. plan_position sets it fresh when it wants a scan.
  goal._shield_scan_pending     = nil
  goal._plan_show_tick          = nil
  goal._plan_logged             = nil
  goal._approach_start          = nil
  goal._approach_last_progress  = nil
  goal._approach_last_dist      = nil
  goal._wall_build_list         = nil
  goal._wall_build_idx          = nil
  -- We are not parked at an engage spot any more. _blitz and _blitz_committed
  -- STAY: we are still this take's commander, or a soldier that already got GO.
  -- Only the handshake timers go, so the re-approach doesn't inherit this one's
  -- clock (same set the old BLITZ_GO_BLOCKED path cleared).
  goal._blitz_ready_since       = nil
  goal._blitz_timeout_ext       = nil
  goal._blitz_prog_bd           = nil
  goal._blitz_prog_tick         = nil
  goal._blitz_wait_since        = nil
  goal._blitz_wait_entry        = nil
  goal._blitz_follow_logged     = nil
  state.squad_blitz_in_position = nil
  -- BLITZ_BLOCKER_PILL (2026-12-08): a new spot makes the blocker record
  -- stale. Several blockers per take are OK (Andrew): the record from the
  -- old spot (planned, building, built or cancelled) is cleared, so a fresh
  -- plan can start at the new standoff while we still carry a pill. A pill
  -- already built at the old spot stays where it is. The GO-hold budget
  -- stays per take (blitz_blocker.on_replan). Waste fix 2026-12-08: a
  -- blocker whose build order is out (the man cannot be recalled) is kept.
  if C.BLITZ_BLOCKER_PILL then
    require("blitz_blocker").on_replan(goal, state.tick)
  end
  -- A re-entered charge has to start its own accounting. Left set, the stall
  -- backstop would still be measuring progress against the FIRST charge and
  -- could fire the moment we arrive at the new spot. (commit_soak_finish is
  -- memoized on goal._soak_finish, so the re-entry does not re-decide the soak.)
  goal._charge_shells           = nil
  goal._charge_last_progress    = nil
  goal._charge_best_d2          = nil
  goal._charge_best_hp          = nil
  goal._charge_armour           = nil
  goal._charge_hits_total       = nil
  -- New spot, new geometry: let every site search again immediately.
  goal._reaim_tick_CHARGE       = nil
  goal._reaim_tick_SHOOT_PILL   = nil
  goal._reaim_tick_BLITZ_GO     = nil
  goal._reaim_tick_SANITY       = nil
  -- The next plan_position tick is a fresh entry: its cleanup clears the old
  -- spot (standoff_*, approach_*, _chosen_deg, aim_*, through_walls, ...).
  -- A caller that runs while that cleanup flag is still set (the shield scan
  -- lane check inside plan_position, or a replan on the first tick after
  -- plan_position) otherwise keeps the old standoff. The angle ban drops the
  -- sweep cache, so the new sweep takes some ticks, and the 3-tick move to
  -- approach saw the old standoff and drove to the banned spot with no
  -- shield scan (bot2 t=5123..5127).
  goal._plan_position_cleared   = nil
end

-- THE HUMAN WALKS ONTO OUR SPOT (C.HUMAN_DECOY_AWARE).  While a human-decoy
-- flag stands on this goal's pill and the human's last seen spot comes within
-- HUMAN_DECOY_MIN_TILES of the chosen standoff (M.hd_spot_dist: projected
-- with C.HUMAN_DECOY_PROJECTED, else straight), plan a fresh spot the usual
-- way (reset_to_plan_position; it does not count as a spot tried), at most
-- once per HUMAN_DECOY_REPICK_TICKS.  Only before the shooting starts: on
-- the way (approach), waiting for a blitz GO, or aiming from the spot of a
-- take that has no walls to waste (a PPT take's walls belong to its spot,
-- so a PPT take re-picks only on the way).
--
-- 2026-10-14 (Andrew, PR #510 review item 3): AT MOST
-- HUMAN_DECOY_REPICK_MAX RE-PICKS PER STANDOFF (0 = no limit).  A human
-- standing still beside the only arc made the bot re-pick every
-- HUMAN_DECOY_REPICK_TICKS and never fire.  With a limit:
--   * the re-pick first looks for a spot outside HUMAN_DECOY_MIN_TILES of
--     the human (the plan's scan spots, else pick_standoff).  None: the bot
--     keeps its spot and takes the pill as usual (HUMAN_DECOY_REPICK ...
--     keep=no spot), and the re-pick is used up;
--   * else the re-pick runs with goal._hd_hard set: every picker treats a
--     spot within HUMAN_DECOY_MIN_TILES of the human as not a choice
--     (M.standoff_spot_level level 2);
--   * a human ally who stops on or next to the spot (the ally rule,
--     C.STANDOFF_AVOID_HUMAN_TILES) also re-picks here, and counts.
-- The count is goal._hd_repicks: it ends with the goal, and a new standoff
-- from any other cause starts it again (standoff_picked).
local HD_REPICK_SUBSTATES = { approach = true, blitz_wait = true, aim = true }
local function repick_allowed(goal)
  if not HD_REPICK_SUBSTATES[goal.substate] or goal._ping_suicide then return false end
  if goal._is_ppt and goal.substate ~= "approach" then return false end
  return true
end

-- A plan_position pick has set goal.standoff_*.  The re-pick's own spot
-- keeps the re-pick counts; a new standoff from any other cause starts them
-- again.  The human allies already on or next to the spot are noted, so
-- only one who comes there later re-picks (the pick fell back onto them).
local function standoff_picked(state, goal, info)
  if goal._repick_pending then
    goal._repick_pending = nil
    goal._hd_hard = nil
  else
    goal._hd_repicks = nil
    goal._ally_repicks = nil
  end
  goal._ally_seen = nil
  goal._ally_at_pick = nil
  local ht = C.STANDOFF_AVOID_HUMAN_TILES or 0
  if ht > 0 and goal.standoff_mx then
    for _, a in ipairs(M.standoff_allies(info, state) or {}) do
      if a.human and math.abs(a.mx - goal.standoff_mx) <= ht
         and math.abs(a.my - goal.standoff_my) <= ht then
        goal._ally_at_pick = goal._ally_at_pick or {}
        goal._ally_at_pick[a.pn] = true
      end
    end
  end
end
M._standoff_picked = standoff_picked   -- unit tests

-- The human ally who has STOPPED on or next to the chosen standoff
-- (C.STANDOFF_AVOID_HUMAN_TILES, Chebyshev): the same world position as
-- the last time this was asked.  One who was there when the spot was
-- picked does not count until he has left and come back.  Answers the
-- ally entry (M.standoff_allies) or nil.
local function standoff_human_stopped(goal, info, state)
  local ht = C.STANDOFF_AVOID_HUMAN_TILES or 0
  if ht <= 0 or not goal.standoff_mx then return nil end
  local seen, now_seen, hit = goal._ally_seen or {}, {}, nil
  local at_pick = goal._ally_at_pick
  for _, a in ipairs(M.standoff_allies(info, state) or {}) do
    if a.human then
      if math.abs(a.mx - goal.standoff_mx) <= ht and math.abs(a.my - goal.standoff_my) <= ht then
        if not (at_pick and at_pick[a.pn]) then
          local prev = seen[a.pn]
          now_seen[a.pn] = { a.x, a.y }
          if prev and prev[1] == a.x and prev[2] == a.y and not hit then hit = a end
        end
      elseif at_pick then
        at_pick[a.pn] = nil
      end
    end
  end
  goal._ally_seen = now_seen
  return hit
end

-- Is there a spot outside HUMAN_DECOY_MIN_TILES of the human to re-pick
-- onto?  The plan's own scan spots when it had them, else pick_standoff
-- under the hard rule.  Read before anything is reset.
local function hd_repick_has_spot(state, goal, world, info)
  local f = state._human_decoy
  local min = C.HUMAN_DECOY_MIN_TILES or 2
  local spots = goal.scan_spots
  if spots and #spots > 0 then
    for _, s in ipairs(spots) do
      if s.has_los and s.mx then
        local d = M.hd_spot_dist(state, f.pmx, f.pmy, s.cx or (s.mx + 0.5), s.cy or (s.my + 0.5))
        if d and d >= min then return true end
      end
    end
    return false
  end
  local pill = world and world.pills and world.pills[goal.target_id]
  if not (pill and info) then return false end
  local was = goal._hd_hard
  goal._hd_hard = true
  local smx, smy = M.pick_standoff(world, info, pill, state, nil, nil, true)
  goal._hd_hard = was
  if not smx then return false end
  local d = M.hd_spot_dist(state, f.pmx, f.pmy, smx + 0.5, smy + 0.5)
  return d ~= nil and d >= min
end

local function human_decoy_repick(state, goal, world, info)
  local f = state._human_decoy
  if not (f and f.tid == goal.target_id and f.hx and goal.standoff_fx and goal.standoff_fy) then
    return
  end
  if not repick_allowed(goal) then return end
  local now = state.tick or 0
  if now - (f.repick_t or -1e9) < (C.HUMAN_DECOY_REPICK_TICKS or 50) then return end
  local min = C.HUMAN_DECOY_MIN_TILES or 5
  local d = M.hd_spot_dist(state, f.pmx, f.pmy, goal.standoff_fx, goal.standoff_fy) or math.huge
  local why = "decoy"
  if d >= min then
    -- The ally rule's trigger: a human ally stopped on or next to the spot.
    local a = standoff_human_stopped(goal, info, state)
    if not a then return end
    why = "ally p" .. tostring(a.pn)
  end
  -- C.HUMAN_DECOY_REPICK_SELF_GATE (Andrew Dec 8 2026, g06 bot1 t=3930):
  -- no re-pick while our own tank is more than HUMAN_DECOY_REPICK_SELF_RANGE
  -- tiles from the current spot.  A tank driving past the spot far ahead of
  -- us is gone before we get there.  Nothing is counted or stamped here, so
  -- the re-pick runs as before once we are in range.
  if C.HUMAN_DECOY_REPICK_SELF_GATE and info and info.tankx and info.tanky then
    local range = C.HUMAN_DECOY_REPICK_SELF_RANGE or 5
    local sdx = info.tankx / 256 - goal.standoff_fx
    local sdy = info.tanky / 256 - goal.standoff_fy
    local d_self = math.sqrt(sdx * sdx + sdy * sdy)
    if d_self > range then
      if _G._PRINT2_ENABLED and now - (f.defer_log_t or -1e9) >= 100 then
        f.defer_log_t = now
        print2(string.format("HUMAN_DECOY_REPICK_DEFER t=%d pill=%s p%s sub=%s standoff=(%.2f,%.2f) human=(%.2f,%.2f) d=%.2f min=%g why=%s d_self=%.2f range=%g",
          now, tostring(goal.target_id), tostring(f.pn), tostring(goal.substate),
          goal.standoff_fx, goal.standoff_fy, f.hx / 256, f.hy / 256, d, min, why,
          d_self, range))
      end
      return
    end
  end
  local max = C.HUMAN_DECOY_REPICK_MAX or 0
  if max > 0 and (goal._hd_repicks or 0) >= max then return end
  f.repick_t = now
  if max > 0 then
    goal._hd_repicks = (goal._hd_repicks or 0) + 1
    if not hd_repick_has_spot(state, goal, world, info) then
      if _G._PRINT2_ENABLED then
        print2(string.format("HUMAN_DECOY_REPICK t=%d pill=%s p%s sub=%s standoff=(%.2f,%.2f) human=(%.2f,%.2f) d=%.2f min=%g why=%s n=%d/%d keep=no spot outside %g",
          now, tostring(goal.target_id), tostring(f.pn), tostring(goal.substate),
          goal.standoff_fx, goal.standoff_fy, f.hx / 256, f.hy / 256, d, min, why,
          goal._hd_repicks, max, min))
      end
      return
    end
    goal._hd_hard = true
  end
  if _G._PRINT2_ENABLED then
    print2(string.format("HUMAN_DECOY_REPICK t=%d pill=%s p%s sub=%s standoff=(%.2f,%.2f) human=(%.2f,%.2f) d=%.2f min=%g why=%s n=%d/%d proj=%s",
      now, tostring(goal.target_id), tostring(f.pn), tostring(goal.substate),
      goal.standoff_fx, goal.standoff_fy, f.hx / 256, f.hy / 256, d, min, why,
      goal._hd_repicks or 0, max, tostring(C.HUMAN_DECOY_PROJECTED == true)))
  end
  goal._repick_pending = true
  reset_to_plan_position(state, goal)
end
M._human_decoy_repick = human_decoy_repick   -- unit tests

-- 2026-10-14 (Andrew, PR #510 review item 3): NO DECOY FLAG ON THIS PILL.
-- A human ally who stops on or next to the chosen spot (after the pick)
-- makes one re-pick per standoff (goal._ally_repicks).  Same substates as
-- the decoy re-pick.  C.STANDOFF_AVOID_HUMAN_TILES = 0: never.
local function ally_spot_repick(state, goal, info)
  if (C.STANDOFF_AVOID_HUMAN_TILES or 0) <= 0 or not goal.standoff_mx then return end
  if not repick_allowed(goal) then return end
  if (goal._ally_repicks or 0) >= 1 then return end
  local a = standoff_human_stopped(goal, info, state)
  if not a then return end
  goal._ally_repicks = 1
  print2(string.format("STANDOFF_ALLY_REPICK t=%d pill=%s sub=%s standoff=(%d,%d) human=p%d at (%d,%d)",
    state.tick or 0, tostring(goal.target_id), tostring(goal.substate),
    goal.standoff_mx, goal.standoff_my, a.pn, a.mx, a.my))
  goal._repick_pending = true
  reset_to_plan_position(state, goal)
end
M._ally_spot_repick = ally_spot_repick   -- unit tests

local function blocked_line_replan(state, goal, pmx, pmy, now)
  goal._sanity_pill_replans = (goal._sanity_pill_replans or 0) + 1
  local tries  = goal._sanity_pill_replans
  local bucket = ban_current_pill_angle(state, goal, pmx, pmy, now)
  if tries >= (C.SANITY_PILL_REPLANS_MAX or 3) then
    -- Hold the pill off the pool too, or pick_goal re-adopts it within a few
    -- ticks and the whole cycle repeats.
    local pid = goal.target_id
    if pid ~= nil then
      state._pp_blacklist = state._pp_blacklist or {}
      state._pp_blacklist[pid] = now + (C.PP_BLACKLIST_TICKS or 500)
    end
    return true, bucket, tries
  end
  -- Pill take v2 retarget (pt2_attack finish): the take shoots another pill
  -- of the goal pill's group. The ban stays on the pill shot (pmx, pmy), but
  -- the new plan is for the goal pill again, as the first plan was. Left on
  -- the shot pill, the next plan used that pill's v1 scan ring (green filter)
  -- and dropped the good spots near the goal pill (c13 gap_e Nov 24: the tank
  -- drove to the far side of the group).
  local gt = goal._pt2 and goal._pt2.goal_target
  if gt and gt.id ~= nil and (goal.mx ~= gt.mx or goal.my ~= gt.my) then
    goal.mx, goal.my, goal.target_id = gt.mx, gt.my, gt.id
  end
  reset_to_plan_position(state, goal)
  return false, bucket, tries
end
M._reset_to_plan_position = reset_to_plan_position   -- unit tests

-- PT2_FAST_SETUP_BODY_FIT: fast setup found the standoff out of the
-- tank's reach (fast_setup.lua plan_from_world sets goal._fs_body_fit).
-- The old path would drive at it for ever, so ban this angle and plan the
-- take again, as for a blocked line. Returns true when it did.
local function fs_body_fit_replan(state, goal, pmx, pmy, now)
  local bf = goal._fs_body_fit
  if not bf then return false end
  goal._fs_body_fit = nil
  goal._fs = nil
  local sofx, sofy = goal.standoff_fx or -1, goal.standoff_fy or -1
  local abandon, bucket, tries = blocked_line_replan(state, goal, pmx, pmy, now)
  print2(string.format("PT2_FAST_SETUP_BODY_FIT_REPLAN t=%d stage=%s pill=(%d,%d) so=(%.2f,%.2f) solid=(%s,%s) ban=%s replans=%d -> %s",
    now, tostring(bf.stage), pmx, pmy, sofx, sofy, tostring(bf.mx), tostring(bf.my),
    tostring(bucket), tries, abandon and "give up" or "plan again"))
  if abandon then
    clear_attack_goal(state, "fast setup: standoff out of the tank's reach")
  end
  return true
end
M._blocked_line_replan    = blocked_line_replan      -- unit tests

-- C.SETUP_NO_WATER (setup_water.lua): the take's setup leg cannot be used
-- (boat / deep sea, too much river, or the road for it could not be built in
-- time). Ban this angle and plan again, as for a blocked line.
local function setup_water_replan(state, goal, pmx, pmy, now, stage, why)
  state._sw_road = nil
  goal._sw = nil
  local afx, afy = goal.approach_fx or -1, goal.approach_fy or -1
  local sfx, sfy = goal.standoff_fx or -1, goal.standoff_fy or -1
  local deg = goal._chosen_deg
  local abandon, bucket, tries = blocked_line_replan(state, goal, pmx, pmy, now)
  print2(string.format("SETUP_WATER t=%d reject stage=%s why=%s pill=(%d,%d) setup=(%.2f,%.2f) standoff=(%.2f,%.2f) deg=%s ban=%s replans=%d -> %s",
    now, stage, tostring(why), pmx, pmy, afx, afy, sfx, sfy, tostring(deg), tostring(bucket), tries,
    abandon and "give up" or "plan again"))
  if abandon then
    clear_attack_goal(state, "setup leg on water on every tried line")
  end
end

-- Blitz GO gate origin, world units (C.BLITZ_GO_GATE_FROM_STANDOFF, fix C,
-- 2026-09-24). A blitz SOLDIER waits at its SETUP point, 2.25 tiles behind its
-- standoff, but the charge fires from the standoff, so the GO-time shot check
-- runs from the planned standoff float point. The commander, and KEEL, use the
-- live tank position.
local function blitz_go_origin(info, goal)
  if C.BLITZ_GO_GATE_FROM_STANDOFF and goal._blitz and not goal._blitz_cmdr
     and goal.standoff_fx and goal.standoff_fy then
    return math.floor(goal.standoff_fx * 256 + 0.5),
           math.floor(goal.standoff_fy * 256 + 0.5)
  end
  return info.tankx, info.tanky
end

-- Blitz GO gate: the LOS margin (C.BLITZ_SPOT_LOS_MARGIN, see spot_margin.lua)
-- on the line from (ox,oy) (world units) to the goal's aim point. When the
-- current aim fails it, try the other aim points (margin + shell test) and
-- re-aim onto the first that passes. Returns nil when the GO may stand, or an
-- obstacle string when no aim point passes both (caller replans).
local function blitz_go_margin(state, goal, world, ox, oy, pmx, pmy, now)
  local margin = C.BLITZ_SPOT_LOS_MARGIN or 0
  if margin <= 0 then return nil end
  local ctx = SM.new_ctx(world, pmx, pmy)
  -- BLITZ_BLOCKER_PILL (review round 2, 2026-12-08): our own blocker sits
  -- next to our line by design, so only its square is left out of the
  -- margin test. Every other blocker still counts. Arena fix 2026-12-08:
  -- also while its pill is pending (start, build), not only built.
  local own_k = C.BLITZ_BLOCKER_PILL and require("blitz_blocker").own_square_key(goal)
  if own_k then ctx.memo[own_k] = false end
  local awx = goal.aim_wx or bit.bor((bit.lshift(pmx, 8)), 128)
  local awy = goal.aim_wy or bit.bor((bit.lshift(pmy, 8)), 128)
  local ok, f = SM.line_margin(ctx, ox / 256.0, oy / 256.0, awx / 256.0, awy / 256.0, margin)
  if ok then return nil end
  print2(string.format(
    "BLITZ_GO_MARGIN t=%d pill=(%d,%d) origin=(%.2f,%.2f) aim=(%.2f,%.2f) blocker=(%d,%d) kind=%s off=%.3f d=%.2f L=%.2f margin=%.2f need=%.3f (=%.2f*%.2f/%.2f) -> try other aims",
    now, pmx, pmy, ox / 256.0, oy / 256.0, awx / 256.0, awy / 256.0,
    f.bx, f.by, tostring(f.kind), f.off, f.d, f.L, margin, f.need, margin, f.d, f.L))
  local idx, nwx, nwy, trees = SM.clear_aim_margin(ox, oy, pmx, pmy, world, margin,
    { ctx = ctx, prefer_idx = goal.aim_idx, site = "go", tick = now })
  if not idx then
    return string.format("LOS margin: blocker (%d,%d) off=%.3f need=%.3f", f.bx, f.by, f.off, f.need)
  end
  set_goal_aim(goal, pmx, pmy, idx, nwx, nwy)
  local w = goal._shield_scan and goal._shield_scan.best
  if w and w.aims and w.aims[idx] then w.best_aim_idx = idx end
  print2(string.format("BLITZ_GO_MARGIN_REAIM t=%d pill=(%d,%d) to=%s(%d) trees=%d",
    now, pmx, pmy, shield.AIM_NAMES[idx] or tostring(idx), idx, trees or 0))
  return nil
end
M._blitz_go_margin = blitz_go_margin   -- unit tests

-- C.BLITZ_CMDR_SPOT_MARGIN (2026-12-31, refit_blitzwait_g3): the commander's
-- own spot pick asks the LOS margin its GO gate asks (blitz_go_margin). Without
-- it the commander drove to a spot whose line touches a base, learned that
-- only at GO with its soldiers waiting, and after 3 such spots dropped the
-- blitz. True for a commander planning its own take.
local function blitz_cmdr_margin_on(state, goal)
  return C.BLITZ_CMDR_SPOT_MARGIN and (C.BLITZ_SPOT_LOS_MARGIN or 0) > 0
     and goal._blitz and state.squad_role == "c" and not state.squad_cmdr
end

-- Our own blocker square stays out of the margin, as in blitz_go_margin.
local function blitz_skip_own_blocker(ctx, goal)
  local k = C.BLITZ_BLOCKER_PILL and require("blitz_blocker").own_square_key(goal)
  if k then ctx.memo[k] = false end
end

-- Does the shield winner w fail the GO gate's margin on every aim? The caller
-- then keeps the sweep's standoff, which blitz_soldier_replan_filter checked.
-- The cover that already stands for w's own aim is left out: the scan picked
-- the spot behind it, so the line runs close to it on purpose
-- (refit_allycommit_on: our pill beside the line).
function M.blitz_cmdr_spot_blocked(state, goal, world, w, pmx, pmy, now)
  if not blitz_cmdr_margin_on(state, goal) then return false end
  local ctx = SM.new_ctx(world, pmx, pmy)
  blitz_skip_own_blocker(ctx, goal)
  local aim = w.aims and w.best_aim_idx and w.aims[w.best_aim_idx]
  for _, q in ipairs(aim and aim.blockers or {}) do ctx.memo[q.my * 256 + q.mx] = false end
  local idx = SM.clear_aim_margin(math.floor(w.cx * 256 + 0.5), math.floor(w.cy * 256 + 0.5),
    pmx, pmy, world, C.BLITZ_SPOT_LOS_MARGIN,
    { ctx = ctx, prefer_idx = w.best_aim_idx, site = "cmdr_shield", tick = now })
  if idx then return false end
  print2(string.format("BLITZ_CMDR_SPOT_BLOCKED t=%d pill=(%d,%d) shield spot=(%.2f,%.2f) -> keep sweep standoff (%s,%s)",
    now, pmx, pmy, w.cx, w.cy, tostring(goal.standoff_fx), tostring(goal.standoff_fy)))
  return true
end

-- Known blitz spots a soldier's own plan_position pick must keep clear of
-- (C.BLITZ_NOSPOT_RENEGOTIATE, 2026-09-25 evening). Recorded case: after a
-- NO-SPOT, bot2's own scan picked a spot 0.25 tile from its commander's bes
-- (122.0745,144.3533). Returns a list of {fx, fy, pn} -- the commander's bes
-- plus the bes of every other soldier of that commander -- or nil when the
-- knob is off, we lead this take, or the goal is not on the blitz pill.
function M._blitz_ally_spots(state, goal, self_pn)
  if not C.BLITZ_NOSPOT_RENEGOTIATE then return nil end
  if not goal or goal._blitz_cmdr or state.squad_role == "c" then return nil end
  local cmdr = state.squad_blitz_accepted or state.squad_cmdr or state.squad_negotiate_cmdr
  if not cmdr or cmdr == self_pn then return nil end
  local call = state.blitz_calls and state.blitz_calls[cmdr]
  local pill = state.squad_blitz_target or state.squad_negotiate_pill or (call and call.pill)
  if pill == nil or pill ~= goal.target_id then return nil end
  local out = {}
  local function add(pn, b)
    if b and b ~= "" then
      local x, y = tostring(b):match("^(%-?[%d.]+),(%-?[%d.]+)$")
      x, y = tonumber(x), tonumber(y)
      if x and y then out[#out + 1] = { x, y, pn } end
    end
  end
  add(cmdr, ally_state.get_key(cmdr, "bes"))
  local now = state.tick or 0
  local dead = state.tank_dead_at
  for pn, slot in ally_state.iter_active(now, C.SQUAD_ALLY_MAX_AGE or 1750) do
    if pn ~= self_pn and pn ~= cmdr and slot.info
       and tonumber(slot.info.cmdr or "") == cmdr
       and not (dead and dead[pn] and dead[pn] > (slot.last_tick or 0)) then
      add(pn, slot.info.bes)
    end
  end
  return out
end

-- First known spot within SQUAD_BLITZ_CLASH_TILES of (fx, fy), as
-- (pn, dist), or nil. No new number: the same clash distance the
-- commander's arbiter uses.
function M._blitz_spot_clash(known, fx, fy)
  if not (known and fx and fy) then return nil end
  local clash = C.SQUAD_BLITZ_CLASH_TILES or 1
  for i = 1, #known do
    local k = known[i]
    local dx, dy = fx - k[1], fy - k[2]
    local dd = math.sqrt(dx * dx + dy * dy)
    if dd <= clash then return k[3], dd end
  end
  return nil
end

-- plan_position filter: skip every LOS spot that clashes with a known blitz
-- spot. Returns (skip, n_los, n_skip) or nil when M._blitz_ally_spots is nil
-- or there is nothing to test.
function M._blitz_ally_spot_filter(state, goal, spots, self_pn)
  local known = M._blitz_ally_spots(state, goal, self_pn)
  if not known or #known == 0 then return nil end
  local now = state.tick or 0
  local skip, n_los, n_skip = {}, 0, 0
  for _, s in ipairs(spots) do
    if s.has_los and s.cx and s.cy then
      n_los = n_los + 1
      local pn, dd = M._blitz_spot_clash(known, s.cx, s.cy)
      if pn then
        skip[s] = true
        n_skip = n_skip + 1
        print2(string.format("BLITZ_ALLY_SPOT_SKIP t=%d pill=#%s spot=(%.2f,%.2f) near p%s dist=%.2f<=%.2f",
          now, tostring(goal.target_id), s.cx, s.cy, tostring(pn), dd,
          C.SQUAD_BLITZ_CLASH_TILES or 1))
      end
    end
  end
  return skip, n_los, n_skip
end

-- A committed blitz SOLDIER whose line was blocked goes back to plan_position
-- (blocked_line_replan) and picks a fresh spot from the same scan as a solo
-- take would. That pick is still a BLITZ spot, so (2026-09-24):
--   * C.BLITZ_SPOT_LOS_MARGIN > 0: skip spots that fail the LOS margin, and
--     remember which aim point passed for the ones that do.
--   * C.BLITZ_SPOT_EXACT_ORIGIN: skip spots within SQUAD_BLITZ_CLASH_TILES of
--     the commander's broadcast standoff (bes). 20260924_224514 bot0: the
--     replan landed on the commander's own standoff (118,142).
-- Returns skip (spot -> true), aims (spot -> {idx, awx, awy}) -- or nil when
-- the filter is off, this is not a committed soldier, or it would leave no
-- spot at all (then plan_position picks exactly as before, and says so).
local function blitz_soldier_replan_filter(state, goal, world, spots, pmx, pmy)
  local cmdr = blitz_cmdr_margin_on(state, goal)
  if not cmdr and not (goal._blitz and goal._blitz_started and not goal._blitz_cmdr
          and state.squad_cmdr) then return nil end
  local margin = C.BLITZ_SPOT_LOS_MARGIN or 0
  local exact  = C.BLITZ_SPOT_EXACT_ORIGIN and not cmdr
  if margin <= 0 and not exact then return nil end
  local now = state.tick or 0
  local cfx, cfy
  if exact then
    local b = ally_state.get_key(state.squad_cmdr, "bes")
    if b and b ~= "" then
      local x, y = b:match("^(%-?[%d.]+),(%-?[%d.]+)$")
      cfx, cfy = tonumber(x), tonumber(y)
    end
  end
  local clash = C.SQUAD_BLITZ_CLASH_TILES or 1
  local ctx = (margin > 0) and SM.new_ctx(world, pmx, pmy) or nil
  if cmdr then blitz_skip_own_blocker(ctx, goal) end
  local skip, aims = {}, {}
  local n_los, n_skip, n_clash, n_margin = 0, 0, 0, 0
  for _, s in ipairs(spots) do
    if s.has_los and s.cx and s.cy then
      n_los = n_los + 1
      local bad = false
      if cfx and cfy then
        local dx, dy = s.cx - cfx, s.cy - cfy
        local dd = math.sqrt(dx * dx + dy * dy)
        if dd <= clash then
          bad = true
          n_clash = n_clash + 1
          print2(string.format("BLITZ_REPLAN_SKIP t=%d spot=(%.2f,%.2f) reason=cmdr_clash cmdr=p%s bes=(%.2f,%.2f) dist=%.2f<=%.2f",
            now, s.cx, s.cy, tostring(state.squad_cmdr), cfx, cfy, dd, clash))
        end
      end
      if not bad and margin > 0 then
        -- The scan shell-tested s.aim_idx from exactly (s.cx,s.cy): trust it.
        local idx, awx, awy = SM.clear_aim_margin(
          math.floor(s.cx * 256 + 0.5), math.floor(s.cy * 256 + 0.5),
          pmx, pmy, world, margin,
          { ctx = ctx, prefer_idx = s.aim_idx, trusted_idx = s.aim_idx,
            trusted_trees = s.aim_trees, site = "replan", tick = now })
        if idx then aims[s] = { idx, awx, awy }
        else bad = true; n_margin = n_margin + 1 end
      end
      if bad then skip[s] = true; n_skip = n_skip + 1 end
    end
  end
  print2(string.format("BLITZ_REPLAN_FILTER t=%d pill=(%d,%d) los=%d skipped=%d (cmdr_clash=%d margin=%d) margin=%.2f%s",
    now, pmx, pmy, n_los, n_skip, n_clash, n_margin, margin,
    (n_los > 0 and n_skip >= n_los) and " -> ALL skipped, pick unfiltered" or ""))
  if n_los == 0 or n_skip >= n_los then return nil end
  return skip, aims
end

-- Fix A, after a blocked replan (C.BLITZ_SPOT_EXACT_ORIGIN): a committed soldier
-- that re-planned has a NEW standoff, but kept broadcasting the OLD engage spot
-- (bes), so the commander's clash check could not see it land on the
-- commander's own standoff. Once plan_position has picked, copy the new
-- standoff into the engage spot the bes broadcast and the arbiter read.
--
-- goal._blitz_brj_resync (set by the committed-soldier brj replan, 2026-09-25)
-- forces the same copy with EXACT off too: the commander must see the NEW spot,
-- or it keeps rejecting the old one. The float falls back to the tile centre
-- when the pick stored none.
local function blitz_sync_engage(state, goal, now)
  local resync = goal._blitz_brj_resync
  if not (C.BLITZ_SPOT_EXACT_ORIGIN or resync) then return end
  local sfx = goal.standoff_fx or (resync and goal.standoff_mx and goal.standoff_mx + 0.5)
  local sfy = goal.standoff_fy or (resync and goal.standoff_my and goal.standoff_my + 0.5)
  if not (goal._blitz_started and state.squad_blitz_engage_mx
          and goal.standoff_mx and goal.standoff_my
          and sfx and sfy) then return end
  if goal.substate == "plan_position" then return end   -- still picking
  goal._blitz_brj_resync = nil
  local efx = state.squad_blitz_engage_fx or (state.squad_blitz_engage_mx + 0.5)
  local efy = state.squad_blitz_engage_fy or (state.squad_blitz_engage_my + 0.5)
  if math.abs(efx - sfx) < 0.01 and math.abs(efy - sfy) < 0.01 then return end
  print2(string.format("BLITZ_ENGAGE_SYNC t=%d pill=#%s old=(%.2f,%.2f) new=(%.2f,%.2f) deg=%s sub=%s%s",
    now, tostring(goal.target_id), efx, efy, sfx, sfy,
    tostring(goal._chosen_deg), tostring(goal.substate), resync and " (brj)" or ""))
  state.squad_blitz_engage_mx, state.squad_blitz_engage_my = goal.standoff_mx, goal.standoff_my
  state.squad_blitz_engage_fx, state.squad_blitz_engage_fy = sfx, sfy
  state.squad_blitz_engage_deg = goal._chosen_deg
  -- 2026-09-26: the reject flag was read against the OLD spot. While we sat
  -- in plan_position this function returned early, so squad.update's
  -- read_cmdr_brj kept matching the commander's brj (still naming the old
  -- spot) against the old engage fields and set the flag again. Left set,
  -- M.blitz_brj_replan below saw it with the NEW spot's key and replanned a
  -- second time for one reject: a good angle banned and one of the
  -- SANITY_PILL_REPLANS_MAX tries used. A reject of the new spot sets it
  -- again at the next read.
  state._blitz_call_rejected = nil
end

-- brj for a COMMITTED soldier (bug, 20260925_105315 bot1 t=3032+): the
-- commander rejected the spot we already committed to (shot_blocked: a pill
-- appeared on our line), but only a NEGOTIATING soldier ever acted on brj, so
-- we drove to the rejected spot forever. Drop the spot: ban its angle and
-- replan (the blocked-line path, same try count and abandon), and re-broadcast
-- the new spot once picked (goal._blitz_brj_resync -> blitz_sync_engage). Once
-- per rejected spot: brj for the old spot keeps arriving until the new bes
-- lands. Returns "none" (nothing to do), "replan" or "abandon" (goal cleared).
function M.blitz_brj_replan(state, goal, pmx, pmy, now)
  if not (state._blitz_call_rejected and state.squad_blitz_accepted
          and goal._blitz_started and not goal._blitz_committed
          and (goal.substate == "approach" or goal.substate == "blitz_wait")) then
    return "none"
  end
  local rfx = state.squad_blitz_engage_fx
              or (state.squad_blitz_engage_mx and state.squad_blitz_engage_mx + 0.5)
  local rfy = state.squad_blitz_engage_fy
              or (state.squad_blitz_engage_my and state.squad_blitz_engage_my + 0.5)
  local rkey = rfx and string.format("%.4f,%.4f", rfx, rfy) or "-"
  if rkey == goal._blitz_brj_spot then return "none" end
  goal._blitz_brj_spot = rkey
  local sub = goal.substate
  local abandon, bucket, tries = blocked_line_replan(state, goal, pmx, pmy, now)
  print2(string.format("BLITZ_BRJ_REPLAN t=%d pill=#%s C%s rejected our committed spot (%s) sub=%s -> %s (ban=%s try %d/%d)",
    now, tostring(goal.target_id), tostring(state.squad_blitz_accepted), rkey,
    tostring(sub), abandon and "abandon" or "replan",
    tostring(bucket), tries or 0, C.SANITY_PILL_REPLANS_MAX or 3))
  if abandon then
    clear_attack_goal(state, string.format("blitz: commander rejected committed spot %d times", tries or 0))
    return "abandon"
  end
  goal._blitz_brj_resync = true
  return "replan"
end
M._blitz_sync_engage = blitz_sync_engage   -- unit tests

-- Soldier blitz_wait backstop follow (C.BLITZ_SOLDIER_WAIT_FOLLOW_CMDR,
-- 2026-09-25 evening). True when the soldier should restart its
-- SQUAD_BLITZ_WAIT_TIMEOUT count from the commander's last message
-- (cslot.last_tick): blitz-only with BLITZ_ONLY_EXTEND_WAIT (the only case a
-- commander extends its wait, at most BLITZ_ONLY_EXTEND_MAX times), the
-- commander's call is open on our pill,
-- its bac names us, and it has sent something since the count last started.
-- Logs BLITZ_WAIT_FOLLOW once per goal.
function M.blitz_soldier_wait_follow(state, goal, cslot, cmdr, self_pn, now)
  if not (C.BLITZ_SOLDIER_WAIT_FOLLOW_CMDR and C.BLITZ_ONLY_EXTEND_WAIT
          and squad.blitz_only(state)) then return false end
  if not (cslot and cslot.info and goal and goal._blitz_wait_since) then return false end
  local call = state.blitz_calls and state.blitz_calls[cmdr]
  if not (call and call.pill == goal.target_id) then return false end
  local named = false
  local bac = cslot.info.bac
  if bac then
    for s in string.gmatch(tostring(bac), "%d+") do
      if tonumber(s) == self_pn then named = true; break end
    end
  end
  if not named then return false end
  local last = cslot.last_tick or 0
  if last <= goal._blitz_wait_since then return false end
  -- Log once, on the first tick the follow keeps us past the old backstop.
  local entry = goal._blitz_wait_entry or goal._blitz_wait_since
  if not goal._blitz_follow_logged
     and (now - entry) > (C.SQUAD_BLITZ_WAIT_TIMEOUT or 1500) then
    goal._blitz_follow_logged = true
    print2(string.format("BLITZ_WAIT_FOLLOW t=%d C%s pill=#%s waited %dt > %d -- commander still calls and accepts us, backstop counts from its last message t=%d",
      now, tostring(cmdr), tostring(goal.target_id), now - entry,
      C.SQUAD_BLITZ_WAIT_TIMEOUT or 1500, last))
  end
  return true
end

-- HUMAN ORDER BLITZ CAP (C.HUMAN_ATTACK_BLITZ_WAIT_MAX_S, 2026-09-28).
-- True when this attack_pill goal is a person's held order (state._order is an
-- attack_pill order on the same pill) and the cap has run out.  The clock
-- starts on the first tick this is asked for that order -- the first tick the
-- bot runs the attack goal for it -- and is kept on state, keyed by the
-- order's oid and take tick, so a replan that rebuilds the goal table does not
-- restart it, and a new order on the same pill does.  0 / nil = no cap, and a
-- goal the bot picked for itself always answers false.
-- update_attack_substate stores the answer in goal._hcap_over every tick; the
-- blitz waits read that field.
function M.human_blitz_cap_over(goal, state, now)
  local cap_s = C.HUMAN_ATTACK_BLITZ_WAIT_MAX_S
  if not (C.BOT_COMMANDS_ENABLED and cap_s and cap_s > 0) then return false end
  local o = state._order
  if not (o and o.kind == "attack_pill" and goal and goal.target_id
          and o.tid == goal.target_id) then
    return false
  end
  local hc = state._hcap
  if not hc or hc.oid ~= o.oid or hc.since ~= o.since then
    hc = { oid = o.oid, since = o.since, t0 = now, logged = false }
    state._hcap = hc
  end
  -- 50 ticks per second.
  if (now - hc.t0) < cap_s * 50 then return false end
  if not hc.logged then
    hc.logged = true
    print2(string.format("HUMAN_BLITZ_CAP t=%d oid=%s pill=#%s sub=%s waited=%d cap=%ds -- person's order: no more blitz waiting",
      now, tostring(o.oid), tostring(goal.target_id), tostring(goal.substate),
      now - hc.t0, cap_s))
  end
  return true
end

-- HUMAN ORDER GATHER CAP (C.HUMAN_ATTACK_GATHER_MAX_S, 2026-09-29).
-- Same order test as human_blitz_cap_over, own clock: it starts on the first
-- tick this is asked for that order, which is the first gather_trees tick
-- (only the gather_trees handler asks).  Kept on state, keyed by oid + take
-- tick, so a replan does not restart it.  True = end gathering now through
-- the PPT_GATHER_TIMEOUT exit.  0 / nil = no cap; a goal the bot picked for
-- itself always answers false.
function M.human_gather_cap_over(goal, state, now)
  local cap_s = C.HUMAN_ATTACK_GATHER_MAX_S
  if not (C.BOT_COMMANDS_ENABLED and cap_s and cap_s > 0) then return false end
  local o = state._order
  if not (o and o.kind == "attack_pill" and goal and goal.target_id
          and o.tid == goal.target_id) then
    return false
  end
  local hc = state._hgcap
  if not hc or hc.oid ~= o.oid or hc.since ~= o.since then
    hc = { oid = o.oid, since = o.since, t0 = now, logged = false }
    state._hgcap = hc
  end
  -- 50 ticks per second.
  if (now - hc.t0) < cap_s * 50 then return false end
  if not hc.logged then
    hc.logged = true
    print2(string.format("HUMAN_GATHER_CAP t=%d oid=%s pill=#%s gathered=%d cap=%ds -- person's order: stop gathering trees",
      now, tostring(o.oid), tostring(goal.target_id), now - hc.t0, cap_s))
  end
  return true
end

-- Commander GO verdict in blitz_wait, as a pure function (unit tests).
--   bo_hold    squad.blitz_only(state) and C.BLITZ_ONLY_EXTEND_WAIT
--   timed_out  READY_TIMEOUT (+ extensions) elapsed
--   ready/total  soldiers ready / committed; party = 1 + total
--   set_inwait   PARKED set: commander + soldiers in a ready substate
--   ext_n        extensions already added on this goal (nil = 0)
--   ext_max      cap on ext_n (nil = C.BLITZ_ONLY_EXTEND_MAX)
-- Returns "extend" (blitz-only, timed out, parked < min, ext_n < ext_max: add
-- a timeout), "abandon" (timed out and party < min; or blitz-only, timed out,
-- parked < min with the extensions used up), "go", or "wait".
-- bo_hold false = exactly the old rules.
-- 2026-09-26: the extensions are capped. With no cap a commander that nobody
-- joined extended forever, its soldiers followed it (BLITZ_SOLDIER_WAIT_FOLLOW
-- _CMDR) and BLITZ_NO_BUILD_ACTIVE kept pill building off the whole time. Once
-- the cap is reached, a blitz-only commander still short of parked tanks gives
-- the take up: blitz-only never charges short.
function M.blitz_cmdr_go_verdict(bo_hold, timed_out, ready, total, party, set_inwait, bmin, ext_n, ext_max)
  local early_go = set_inwait >= bmin
  if bo_hold and timed_out and not early_go then
    ext_max = ext_max or C.BLITZ_ONLY_EXTEND_MAX or 3
    if (ext_n or 0) < ext_max then return "extend" end
    return "abandon"
  end
  if timed_out and party < bmin then return "abandon" end
  local go_now
  if bo_hold then
    go_now = early_go                  -- parked set >= MIN, nothing else
  else
    go_now = (ready >= total and party >= bmin) or timed_out or early_go
  end
  return go_now and "go" or "wait"
end

-- ── C / Lua parity self-check ────────────────────────────────────────────
-- Set _G.GH_ATTACK_PARITY_CHECK (or pass the "attackparity" token in
-- -bot-init's [arg]) and every C evaluation is repeated through the Lua
-- sweep, the two answers logged as one ATTACK_PARITY line.  Purely
-- diagnostic: the decision returned is always the C one, whatever this
-- prints.  The re-entry is what _parity_lua_only guards -- without it the
-- second call would take the C fast path again and compare C with itself.
--
-- The whole harness lives inside `if BRAIN_DEBUG_MODE`, so lua_strip removes
-- it from opt/ and production never sees the flag, the second sweep, or the
-- string formatting.  _parity_lua_only stays OUTSIDE that block: the sweep
-- reads it, and in opt/ it must still resolve to a plain `false` upvalue.
local _parity_lua_only = false

if BRAIN_DEBUG_MODE then
  local _pa = rawget(_G, "BRAIN_INIT_ARG")
  if type(_pa) == "string" and _pa:find("attackparity", 1, true) then
    _G.GH_ATTACK_PARITY_CHECK = true
  end

  -- Same spot? Decision parity is (exists, mx, my, deg); the score is
  -- compared separately because C sums the ellipse in a different order and
  -- may land an ulp away.
  local PARITY_SCORE_TOL = 1e-6

  function M._parity_check(pill, world, scan_step, phase, state, tmx, tmy,
                           c_score, c_mx, c_my, c_deg, dbl)
    if not _G.GH_ATTACK_PARITY_CHECK then return end
    _parity_lua_only = true
    local ok, l_score, _, l_spot = pcall(M.evaluate_pill_difficulty,
      pill, world, false, scan_step, phase, state, tmx, tmy, nil, nil, nil, dbl)
    _parity_lua_only = false
    if not ok then
      print2(string.format("ATTACK_PARITY pill=(%d,%d) LUA_ERROR=%s",
             pill.mx or -1, pill.my or -1, tostring(l_score)))
      return
    end
    local c_has = (c_mx or -1) >= 0
    local l_has = (l_spot ~= nil)
    local l_mx  = l_has and l_spot.mx or -1
    local l_my  = l_has and l_spot.my or -1
    local l_deg = l_has and l_spot.deg or -1
    local verdict
    if c_has ~= l_has or (c_has and (c_mx ~= l_mx or c_my ~= l_my or c_deg ~= l_deg)) then
      verdict = "MISMATCH"
    else
      local a = c_has and c_score or 0
      local b = l_has and l_score or 0
      local d = math.abs(a - b)
      if d > PARITY_SCORE_TOL * math.max(1, math.abs(a)) then
        verdict = string.format("SCOREDRIFT(%.9g)", d)
      else
        verdict = "MATCH"
      end
    end
    print2(string.format(
      "ATTACK_PARITY pill=(%d,%d) id=%s C=(%.6f,%d,%d,%d) LUA=(%.6f,%d,%d,%d) %s",
      pill.mx or -1, pill.my or -1, tostring(pill.id),
      c_has and c_score or -1, c_mx or -1, c_my or -1, c_deg or -1,
      l_has and l_score or -1, l_mx, l_my, l_deg, verdict))
  end
end

-- dbl (PT2_DOUBLE_TAKE_DISCOUNT, pt2_dbl.lua): nil, or a double take's
-- exclusions { contrib = A's contrib plus every other chain pill's, summed
-- per tile (scan B subtracts it in place of A's alone), cov_excl = {tile_key
-- = n} other chain pills whose disk covers the tile (scan A takes n off the
-- coverage) }. C and Lua read the same two tables.
function M.evaluate_pill_difficulty(pill, world, detailed, scan_step, phase, state, tmx, tmy,
                                     start_deg, end_deg, acc, dbl)
  -- Per-section diagnostic accumulators. Sub-µs to update; enables
  -- breakdown of where the ~2 ms first-eval cost lives. Logged via
  -- optimize.log when total > 1 ms.
  local _t_func0      = clock_us()
  -- Chunked mode: caller passes acc + an explicit [start_deg, end_deg]
  -- range. We accumulate into acc and skip the post-loop two-pass
  -- selection (caller does that via M.finalize_pill_eval once all
  -- chunks are done). Single-shot mode: acc is nil, we run the full
  -- 0..359 loop and the post-loop selection in one call (legacy).
  local chunked    = acc ~= nil and not acc._single
  acc              = acc or M.new_pill_eval_acc(detailed)
  local pmx, pmy = pill.mx, pill.my
  local step_deg = scan_step or C.ATTACK_SCAN_DEGREES

  -- C fast path: skip the per-tile Lua overhead entirely.
  -- Only activates for the non-detailed hot path (step=5, no banned angles).
  -- _parity_lua_only is set only by the parity self-check below, which
  -- re-enters this function to run the Lua sweep it is comparing against.
  if not detailed and gh_attack and step_deg == 5 and not _parity_lua_only
      and not acc.walls
      and not (state and state.banned_pill_angles
               and state.banned_pill_angles[pmy * 256 + pmx]) then
    -- The WHOLE world, not just world.pill_at: the C sweep needs base_at and
    -- the live world.pills table too (hostile bases penalise the maneuver
    -- area, and the clear-aim gate rejects a spot whose only shot lines are
    -- crossed by a base or a live pill).  Passing the world table is also
    -- what selects the C parity evaluator -- GoalHunter 1.5 / 1.6 link the
    -- same C object and still pass a bare pill_at, which keeps them on the
    -- frozen legacy evaluator.
    U.mark_base_shell_pass(world)   -- C reads base._shell_pass_land
    gh_attack.sync_pill_at(world, pmx, pmy)
    local phase_not_opening = (phase and phase ~= "opening") and true or false
    local self_contrib = threat.pill_contrib and threat.pill_contrib[pmy * 256 + pmx] or nil
    if dbl then self_contrib = dbl.contrib end
    -- C.BLOCKER_MIN_LANE_BRAD is read here on every call (not at
    -- init_stamps), so a cfg= override reaches the C clear-aim test too.
    local c_score, c_mx, c_my, c_deg = gh_attack.evaluate_pill_difficulty(
      pmx, pmy, step_deg, phase_not_opening,
      tmx or -1, tmy or -1, self_contrib, C.BLOCKER_MIN_LANE_BRAD or 0,
      dbl and dbl.cov_excl or nil,
      -- arg 10: C.STANDOFF_NO_WATER, the C sweep skips boat squares too
      -- (river / deep sea are never passable there), as the Lua sweep below.
      C.STANDOFF_NO_WATER and true or false,
      -- args 11..13: C.SETUP_NO_WATER, the setup leg rule of the Lua sweep
      -- below (setup_water.spot_cost): penalty (nil = off), river max, offset.
      C.SETUP_NO_WATER and (C.SETUP_RIVER_PENALTY or 150) or nil,
      C.SETUP_RIVER_ROAD_MAX or 3, C.ATTACK_APPROACH_OFFSET or 2.25)
    if BRAIN_DEBUG_MODE then
      -- Parity self-check (diagnostic only; never changes what is returned).
      -- Whole block is stripped from opt/, so production pays nothing even
      -- with the flag on.
      M._parity_check(pill, world, scan_step, phase, state, tmx, tmy,
                      c_score, c_mx, c_my, c_deg, dbl)
    end
    -- C.STANDOFF_NO_WATER, belt and braces: the C sweep skips boat squares
    -- itself (arg 10), so this only fires on an older exe that ignores the
    -- arg. Then a C winner on a boat (or water) square falls through to the
    -- Lua sweep below, which skips those squares and takes the next best spot.
    local c_water = c_mx >= 0 and ST.skip(state, "pill_eval_c", c_mx, c_my, pill, nil)
    if c_mx >= 0 and not c_water then
      return c_score, nil, { mx = c_mx, my = c_my, deg = c_deg, score = c_score }
    elseif not c_water and not C.ATTACK_PILL_WALL_FALLBACK then
      return math.huge, nil, nil
    end
    -- No spot from C and the wall pass is on: the C sweep has no wall pass,
    -- so run the Lua sweep below with built walls counted as shells.
    if not c_water then acc.walls = true end
  end
  -- Wall pass (C.ATTACK_PILL_WALL_FALLBACK): built walls do not block a spot's
  -- line, they add the shells needed to shoot through them (see
  -- spot_margin.aim_line_trees). Pills and bases still block.
  local walls = acc.walls and true or false
  local _walls_prev = SM.walls_ok

  local R = C.ATTACK_PILL_STANDOFF
  -- Banned-angle map for this pill (set by approach-timeout handler).
  -- nil if state isn't passed (legacy callers / unit tests) or this
  -- pill has no bans.
  local banned_for_pill = nil
  local now_for_ban = 0
  if state and state.banned_pill_angles then
    banned_for_pill = state.banned_pill_angles[pmy * 256 + pmx]
    now_for_ban = state.tick or 0
  end
  local safe_r = C.ATTACK_SAFE_RADIUS
  -- Pick the right precomputed stamp set for this scan resolution.
  -- Falls back to nil for other step values (the runtime then uses
  -- the slower tile_in_ellipse path).
  local stamps = (step_deg == 5) and ELLIPSE_STAMPS_5DEG
              or (step_deg == 45) and ELLIPSE_STAMPS_45DEG
              or nil

  -- Abort-safe accumulation: this chunk's spots go into SCRATCH tables and are
  -- merged into acc only at the write-back below. The per-tick budget hook kills
  -- a chunk by unwinding the whole think, so appending straight into acc.spots /
  -- acc.all_valid (which is what binding to them did — they're the same table
  -- objects) left the killed chunk's partial results behind; the identical
  -- retry then appended them again, every tick, forever.
  local spots      = detailed and {} or nil
  local all_valid  = {}
  local best_score = acc.best_score
  local best_spot  = acc.best_spot
  -- Hoist diagnostic locals out of acc so the inner-loop body can still
  -- use them by short name (kept the same names so the body code didn't
  -- have to change). Written back to acc just before return.
  local _angles_total = acc._angles_total
  local _angles_los   = acc._angles_los
  local _angles_pass  = acc._angles_pass
  local _t_los        = acc._t_los
  local _t_scan_a     = acc._t_scan_a
  local _t_scan_b     = acc._t_scan_b

  -- Cache frequently-accessed tables as locals — single table index per
  -- tile in the stamp loops, no function call overhead, no GC pressure.
  local _pill_grid_at = gh_threat and gh_threat.pill_grid_at
  local _cov_grid_at  = gh_threat and gh_threat.cov_grid_at
  local _base_at     = world.base_at
  local _pill_at     = world.pill_at
  local _ttype       = U.ttype
  local _in_map      = U.in_map
  local _self_pcontrib = threat.pill_contrib[pmy * 256 + pmx]
  local _cov_excl = nil
  if dbl then _self_pcontrib, _cov_excl = dbl.contrib, dbl.cov_excl end
  local _t_prefetch_us = 0

  -- Chunked range: [start_deg, end_deg] step step_deg. Single-shot
  -- callers pass nil, nil → full 0..359 sweep.
  local _lo = start_deg or 0
  local _hi = end_deg   or 359
  for deg = _lo, _hi, step_deg do
    -- Skip banned approach angles (set by approach timeout). 5° bucket.
    if banned_for_pill then
      local bucket = math.floor((deg % 360) / 5) * 5
      local exp = banned_for_pill[bucket]
      if exp and now_for_ban < exp then goto next_spot end
    end
    local rad = math.rad(deg)
    local cx = pmx + 0.5 + math.sin(rad) * R
    local cy = pmy + 0.5 - math.cos(rad) * R
    local mx = math.floor(cx)
    local my = math.floor(cy)
    if not U.in_map(mx, my) then goto next_spot end

    local tt = U.ttype(mx, my)
    local passable = (C.TERRAIN_COST_LAND[tt] or 9999) < 9999 and not U.is_water(tt)
    if not passable then goto next_spot end
    -- C.STANDOFF_NO_WATER: no spot on a boat square (a shell fired from a boat
    -- stops on the first land square). River / deep sea are already out above.
    if ST.skip(state, "pill_eval", mx, my, pill, nil) then goto next_spot end
    -- C.SETUP_NO_WATER: the leg from this spot's setup point to the spot. A
    -- boat / deep sea square or too much river rejects the spot; a river leg
    -- costs SETUP_RIVER_PENALTY below (the C sweep's args 11..13 do the same).
    local _sw_pen = 0
    if C.SETUP_NO_WATER then
      _sw_pen = SW.spot_cost(cx, cy, math.sin(rad), -math.cos(rad), _ttype)
      if not _sw_pen then goto next_spot end
    end

    -- LOS test: use precomputed stamp (intermediate tiles the ray crosses
    -- from the spot to each of 5 aim points on the pill). Any clear aim
    -- wins. Falls back to pill_shots_clear for non-5° step sizes.
    _angles_total = _angles_total + 1
    local _t_los0 = clock_us()
    local has_los = false
    local _los_stamp = LOS_STAMPS_5DEG and LOS_STAMPS_5DEG[deg]
    if walls then
      has_los = true   -- the shell test below is the whole test in the wall pass
    elseif _los_stamp and step_deg == 5 then
      local _bpk = pmy * 256 + pmx   -- base pill key
      for _ai = 1, 5 do
        local _blocked = false
        local _aim = _los_stamp.aims[_ai]
        for _ti = 1, #_aim do
          local _off = _aim[_ti]
          local _tx, _ty = pmx + _off.dx, pmy + _off.dy
          local _ttt = _ttype(_tx, _ty)
          if _ttt == C.T_BUILDING or _ttt == C.T_HALFBUILD then
            _blocked = true; break
          end
          if _pill_at[_bpk + _off.key_offset] then
            _blocked = true; break
          end
        end
        if not _blocked then has_los = true; break end
      end
    else
      local spot_wx = bit.bor((bit.lshift(mx, 8)), 128)
      local spot_wy = bit.bor((bit.lshift(my, 8)), 128)
      has_los = PF.pill_shots_clear(spot_wx, spot_wy, pill, world,
                                    cpf.SHOT_TANK, 0)
    end
    _t_los = _t_los + (clock_us() - _t_los0)

    -- ── Clear-aim gate ──
    -- A spot we cannot actually shoot the pill from is no spot at all, so it is
    -- rejected here the same way an impassable or banned tile is — it never
    -- enters spots/all_valid, and nothing downstream can pick it. The stamp LOS
    -- above is only a cheap pre-filter (walls + pills, tile centres, no bases,
    -- no trees, no shell physics); this is the real shell simulation from the
    -- spot's precise float position, and it also decides WHICH point on the pill
    -- this spot will aim at. Only spots that got past the stamp pay for it, and
    -- a clear centre costs a single simulation.
    local aim_idx, aim_wx, aim_wy, aim_trees
    if has_los then
      local _t_aim0 = clock_us()
      SM.walls_ok = walls
      aim_idx, aim_wx, aim_wy, aim_trees = spot_clear_aim(cx, cy, pmx, pmy, world)
      SM.walls_ok = _walls_prev
      _t_los = _t_los + (clock_us() - _t_aim0)
      if not aim_idx then goto next_spot end
    end

    local score_a, score_b, score_d, score_e, total_score = 0, 0, 0, 0, 999
    local maneuver_tiles = nil  -- only populated in BRAIN_DEBUG_MODE
    if has_los then
      local total_danger = 0
      local safe_tiles = 0
      local terrain_penalty = 0
      -- Ellipse oriented toward the pill: long axis = radial (safe_r),
      -- short axis = tangential (safe_r / 3).  Compute unit vector from
      -- spot toward pill to define the axes.
      local edx = pmx + 0.5 - cx
      local edy = pmy + 0.5 - cy
      local elen = math.sqrt(edx * edx + edy * edy)
      if elen < 0.01 then edx, edy, elen = 0, -1, 1 end
      local ux, uy = edx / elen, edy / elen  -- radial (toward pill)
      local vx, vy = -uy, ux                 -- tangential (perpendicular)
      -- Match the stamp + inspector viz: r_long sourced from safe_r
      -- so all three (runtime fallback, precomputed stamp, drawn
      -- ellipse) stay in lockstep.
      local r_long  = safe_r         -- radial half-length
      local r_short = safe_r / 3.0   -- tangential half-width

      -- Pre-compute crossfire: count hostile pills where ANY ellipse tile
      -- is in range.  Once a pill is marked as covering, skip to the next.
      -- Iterate up to ceil(r_long) + 1 to cover the long axis (buffer for the
      -- offset between integer tile mx,my and the precise float spot cx,cy).
      local iter_r = math.ceil(r_long) + 1
      -- Use the precomputed ellipse stamp for this angle if available;
      -- otherwise fall back to the slower nested-loop + tile_in_ellipse
      -- path. The stamp is a flat list of (dx, dy) offsets relative to
      -- the spot tile (mx, my) — exactly the tiles inside the ellipse
      -- for this angle.
      local stamp = stamps and stamps[deg] or nil

      -- Build tile_in_ellipse only when the stamp fallback is needed.
      -- Hoisted here so both scan A and scan B else-branches can share it.
      local tile_in_ellipse = nil
      if not stamp then
        tile_in_ellipse = function(sx, sy)
          for _, off in ipairs(_TILE_SAMPLE_OFFSETS) do
            local rel_x = (sx + off[1]) - cx
            local rel_y = (sy + off[2]) - cy
            local pu = rel_x * ux + rel_y * uy
            local pv = rel_x * vx + rel_y * vy
            if (pu*pu)/(r_long*r_long) + (pv*pv)/(r_short*r_short) <= 1.0 then
              return true
            end
          end
          return false
        end
      end

      _angles_los = _angles_los + 1

      -- ── Crossfire (Scan A) ──
      -- Worst (highest-coverage) tile in the BACK HALF of the ellipse
      -- (away from the pill). The pill-side half is already expected to
      -- take fire from the target — only unexpected crossfire from behind
      -- matters for positioning. Tiles with positive projection onto ux,uy
      -- (toward pill) are skipped.
      local _t_a0 = clock_us()
      local max_coverage = 0
      local _base_key = my * 256 + mx
      if stamp then
        for i = 1, #stamp do
          local off = stamp[i]
          if off.proj <= 0 then
            local cov = _cov_grid_at and _cov_grid_at(_base_key + off.key_offset) or 0
            if _cov_excl then cov = cov - (_cov_excl[_base_key + off.key_offset] or 0) end
            if cov > max_coverage then max_coverage = cov end
          end
        end
      else
        for dy2 = -iter_r, iter_r do
          for dx2 = -iter_r, iter_r do
            local proj = dx2 * ux + dy2 * uy
            if proj <= 0 then
              local sx2, sy2 = mx + dx2, my + dy2
              if tile_in_ellipse(sx2, sy2) and _in_map(sx2, sy2) then
                local cov = _cov_grid_at and _cov_grid_at(sy2 * 256 + sx2) or 0
                if _cov_excl then cov = cov - (_cov_excl[sy2 * 256 + sx2] or 0) end
                if cov > max_coverage then max_coverage = cov end
              end
            end
          end
        end
      end
      if max_coverage > 1 then
        score_e = 100 * (max_coverage - 1)
      end
      _t_scan_a = _t_scan_a + (clock_us() - _t_a0)

      -- ── Maneuver area scan (Scan B) ──
      local _t_b0 = clock_us()
      local forest_count = 0
      if stamp then
        for i = 1, #stamp do
          local off = stamp[i]
          if off.proj > 0 then goto next_scan_b_tile end
          local sx, sy = mx + off.dx, my + off.dy
          local key = _base_key + off.key_offset
          local d = _pill_grid_at and _pill_grid_at(key) or 0
          if _self_pcontrib then
            local sd = _self_pcontrib[key]
            if sd then d = math.max(0, d - sd) end
          end
          local tt = _ttype(sx, sy)
          if tt == C.T_FOREST then forest_count = forest_count + 1 end
          total_danger = total_danger + d
          safe_tiles = safe_tiles + 1
          local be = _base_at[key]
          if tt == C.T_DEEPSEA or (be and be.base and be.base.owner == "hostile") then
            terrain_penalty = terrain_penalty + 1000
          elseif tt == C.T_BUILDING or tt == C.T_HALFBUILD or tt == C.T_SWAMP
              or tt == C.T_RIVER   or tt == C.T_PILLBOX then
            terrain_penalty = terrain_penalty + 100
          else
            local plist = _pill_at[key]
            if plist then
              for _, e in ipairs(plist) do
                if e.pill and e.pill.owner == "friendly" and (e.pill.health or 0) > 0 then
                  terrain_penalty = terrain_penalty + 100; break
                end
              end
            end
          end
          if BRAIN_DEBUG_MODE then
            if not maneuver_tiles then maneuver_tiles = {} end
            maneuver_tiles[#maneuver_tiles + 1] = { val = math.floor(d + 0.5), x = sx, y = sy }
          end
          ::next_scan_b_tile::
        end
      else
        for dy = -iter_r, iter_r do
          for dx = -iter_r, iter_r do
            local proj2 = dx * ux + dy * uy
            if proj2 > 0 then goto next_scan_b_fb end
            local sx, sy = mx + dx, my + dy
            if tile_in_ellipse(sx, sy) and _in_map(sx, sy) then
              local key = sy * 256 + sx
              local d = _pill_grid_at and _pill_grid_at(key) or 0
              if _self_pcontrib then
                local sd = _self_pcontrib[key]
                if sd then d = math.max(0, d - sd) end
              end
              local tt = _ttype(sx, sy)
              if tt == C.T_FOREST then forest_count = forest_count + 1 end
              total_danger = total_danger + d
              safe_tiles = safe_tiles + 1
              local be = _base_at[key]
              if tt == C.T_DEEPSEA or (be and be.base and be.base.owner == "hostile") then
                terrain_penalty = terrain_penalty + 1000
              elseif tt == C.T_BUILDING or tt == C.T_HALFBUILD or tt == C.T_SWAMP
                  or tt == C.T_RIVER   or tt == C.T_PILLBOX then
                terrain_penalty = terrain_penalty + 100
              else
                local plist = _pill_at[key]
                if plist then
                  for _, e in ipairs(plist) do
                    if e.pill and e.pill.owner == "friendly" and (e.pill.health or 0) > 0 then
                      terrain_penalty = terrain_penalty + 100; break
                    end
                  end
                end
              end
              if BRAIN_DEBUG_MODE then
                if not maneuver_tiles then maneuver_tiles = {} end
                maneuver_tiles[#maneuver_tiles + 1] = { val = math.floor(d + 0.5), x = sx, y = sy }
              end
            end
            ::next_scan_b_fb::
          end
        end
      end
      if forest_count > 0 then
        total_danger = math.max(0, total_danger - forest_count * 0.75)
      end
      score_a = safe_tiles > 0 and (total_danger / safe_tiles) or 999
      score_b = 0
      if total_danger / math.max(1, safe_tiles) >= C.ATTACK_DANGER_HOTSPOT then
        score_b = 10
      end
      score_d = terrain_penalty
      total_score = score_a + score_b + score_d + score_e
      -- Prefer a spot whose CHOSEN aim line crosses fewer trees — each tree eats
      -- a shell before the pill takes one. This is the line we will really
      -- shoot down (the clear-aim gate above picked it), not the pill centre.
      -- Pills, bases and walls no longer score anything here: a spot with no
      -- clean line to ANY of the five aim points was rejected outright by the
      -- gate, so there is nothing left for STANDOFF_SHOT_BLOCKED_PENALTY to
      -- soften. It used to be the only defence, and a 200-point nudge is not a
      -- defence — 20260831_173448 bot2 took a spot with our own pill dead on the
      -- centre line anyway, because the rest of the spot scored well enough.
      if aim_trees and aim_trees > 0 then
        total_score = total_score + aim_trees * (C.STANDOFF_SHOT_TREE_PENALTY or 8)
      end
      -- C.SETUP_NO_WATER: a river leg (set above, 0 for land or knob off).
      if _sw_pen > 0 then total_score = total_score + _sw_pen end
      -- Mid/late-game spots deep in enemy influence are much riskier to
      -- hold during the take — boost their cost so we prefer takes
      -- through friendlier or contested ground when one exists.
      local hostile_inf_mult = 1
      if phase and phase ~= "opening" then
        local infl = cpf.influence_at(mx, my) or 0
        if infl <= C.PILL_TAKE_HOSTILE_INF_THRESHOLD then
          hostile_inf_mult = C.PILL_TAKE_HOSTILE_INF_MULT
          total_score = total_score * hostile_inf_mult
        end
      end
      local spot_ref = nil
      if detailed then
        spot_ref = {
          cx = cx, cy = cy, mx = mx, my = my,
          has_los = has_los,
          score_a = score_a, score_b = score_b, score_d = score_d, score_e = score_e,
          total_score = total_score, deg = deg,
          -- The point on the pill this spot can actually hit (world units) plus
          -- how many trees are in the way. plan_position copies these onto the
          -- goal so charge/engage and the blitz GO gate all use the same line.
          aim_idx = aim_idx, aim_wx = aim_wx, aim_wy = aim_wy, aim_trees = aim_trees,
          walls = walls or nil,
          maneuver_tiles = BRAIN_DEBUG_MODE and maneuver_tiles or nil,
        }
        spots[#spots + 1] = spot_ref
      end
      all_valid[#all_valid + 1] = {
        mx = mx, my = my, cx = cx, cy = cy, score = total_score, deg = deg,
        hostile_inf_mult = hostile_inf_mult,
        aim_idx = aim_idx, aim_wx = aim_wx, aim_wy = aim_wy, aim_trees = aim_trees,
        walls = walls or nil,
        spot = spot_ref,
      }
      _angles_pass = _angles_pass + 1
      _t_scan_b = _t_scan_b + (clock_us() - _t_b0)
    end
    ::next_spot::
  end

  -- Write the diagnostic + accumulator state back to acc so the next
  -- chunk (and the legacy single-shot post-loop) sees the latest. Everything
  -- from here down is append-only bookkeeping — nothing above this point
  -- mutated acc, so a budget kill mid-loop leaves acc exactly as it arrived and
  -- the retry re-does the chunk cleanly instead of duplicating it.
  if spots then
    local dst = acc.spots
    if dst then
      local n = #dst
      for i = 1, #spots do dst[n + i] = spots[i] end
    else
      acc.spots = spots
    end
  end
  do
    local dst = acc.all_valid
    if dst then
      local n = #dst
      for i = 1, #all_valid do dst[n + i] = all_valid[i] end
    else
      acc.all_valid = all_valid
    end
  end
  acc.best_score    = best_score
  acc.best_spot     = best_spot
  acc._angles_total = _angles_total
  acc._angles_los   = _angles_los
  acc._angles_pass  = _angles_pass
  acc._t_los        = _t_los
  acc._t_scan_a     = _t_scan_a
  acc._t_scan_b     = _t_scan_b
  acc._t_prefetch_us = _t_prefetch_us
  -- Accumulate this chunk's wall time so finalize_pill_eval emits the
  -- correct cumulative total when BRAIN_PROFILE_LOG is on.
  acc._t_total_us   = (acc._t_total_us or 0) + (clock_us() - _t_func0)

  -- Chunked mode skips the post-loop two-pass selection; caller invokes
  -- M.finalize_pill_eval(acc, tmx, tmy) once all chunks are done. Returns the
  -- MERGED list (acc.spots), not this chunk's scratch — same contract as before
  -- the scratch tables were introduced.
  if chunked then
    return nil, acc.spots, nil
  end

  -- Single-shot mode: run the two-pass selection now (writes best_score,
  -- best_spot back into acc) and return the legacy triple.
  local f_score, f_spots, f_best = M.finalize_pill_eval(acc, tmx, tmy)
  if f_best == nil and C.ATTACK_PILL_WALL_FALLBACK and not walls
     and not _parity_lua_only then
    -- No spot with a wall-free line: run the wall pass over the whole ring.
    local wacc = M.new_pill_eval_acc(detailed)
    wacc.walls = true
    wacc._single = true
    return M.evaluate_pill_difficulty(pill, world, detailed, scan_step, phase, state,
                                      tmx, tmy, nil, nil, wacc, dbl)
  end
  return f_score, f_spots, f_best
end

-- =========================================================================
-- evaluate_tank_standoff — find best engagement position around enemy tank.
--
-- Walks the Manhattan-distance==R boundary around the enemy tank
-- (R = TANK_COMBAT_STANDOFF_RANGE), filters tiles that are impassable
-- or wall-blocked LOS, and picks the cheapest reachable one from the
-- tank-rooted Dijkstra slate (KIND_NORMAL).  Mirror of the kill_lgm
-- engage-spot picker in goals.refresh_kill_lgm — same pattern,
-- different range and target.
--
-- Falls back to a geometric point on the direct line enemy→tank at
-- distance R when the Dijkstra slate hasn't reached any boundary tile
-- (cold start / unreachable).
--
-- See M.evaluate_tank_standoff_ring8 for the prior 8-position ring
-- approach (preserved for reference, currently unused).
--
-- Returns: best_mx, best_my, best_score, path_cost, shells_on_arrival,
--          scan_spots, best_deg, or nil if no valid standoff position.
-- =========================================================================
function M.evaluate_tank_standoff(et, tmx, tmy, info, world, state)
  local R = C.TANK_COMBAT_STANDOFF_RANGE
  local boat = (info.inboat and 1) or 0
  local best_cost = math.huge
  local best_mx, best_my = nil, nil
  local scan_spots = {}
  -- 2026-10-14 (Andrew, PR #510 review item 3): the ally rule
  -- (M.standoff_allies).  ok_* = the cheapest spot not on an ally; with
  -- none, the pick is as before.
  local allies = M.standoff_allies(info)
  local ok_cost, ok_mx, ok_my, n_ally = math.huge, nil, nil, 0

  -- Walk Manhattan boundary (|dx| + |dy| == R) around the enemy tank.
  -- ~4*R tiles total (28 for R=7) — cheap.
  for dx = -R, R do
    local dy_abs = R - math.abs(dx)
    local _ys = (dy_abs == 0) and { 0 } or { dy_abs, -dy_abs }
    for _, dy in ipairs(_ys) do
      local mx = et.mx + dx
      local my = et.my + dy
      if U.in_map(mx, my) then
        local tt = U.ttype(mx, my)
        local passable = (C.TERRAIN_COST_LAND[tt] or 9999) < 9999
                         and not U.is_water(tt)
        if passable then
          -- Need clear LOS to the enemy tank from this position — a
          -- walled-off engage spot is worthless.
          local wall_hp = PF.wall_hp_between(mx, my, et.mx, et.my)
          if wall_hp == 0 then
            local c = cpf.smart_cost_dij_only(cpf.KIND_NORMAL, mx, my, boat)
            scan_spots[#scan_spots + 1] = {
              cx = mx + 0.5, cy = my + 0.5, mx = mx, my = my,
              has_los = true, total_score = c or 99999,
            }
            if c and c < best_cost then
              best_cost = c
              best_mx, best_my = mx, my
            end
            if c and allies then
              if M.standoff_ally_hit(allies, mx, my) then
                n_ally = n_ally + 1
              elseif c < ok_cost then
                ok_cost, ok_mx, ok_my = c, mx, my
              end
            end
          else
            scan_spots[#scan_spots + 1] = {
              cx = mx + 0.5, cy = my + 0.5, mx = mx, my = my,
              has_los = false, total_score = 999, reason = "wall_blocked",
            }
          end
        else
          scan_spots[#scan_spots + 1] = {
            cx = mx + 0.5, cy = my + 0.5, mx = mx, my = my,
            has_los = false, total_score = 999, reason = "impassable",
          }
        end
      end
    end
  end

  if n_ally > 0 and best_mx then
    if _G._PRINT2_ENABLED then
      print2(string.format("STANDOFF_ALLY_RULE src=tank_standoff enemy=(%d,%d) ruled_out=%d best=(%d,%d) -> %s",
        et.mx, et.my, n_ally, best_mx, best_my,
        ok_mx and string.format("(%d,%d)", ok_mx, ok_my) or "none left, as before"))
    end
    if ok_mx then best_cost, best_mx, best_my = ok_cost, ok_mx, ok_my end
  end

  -- Geometric fallback: Dijkstra slate hasn't reached any boundary
  -- tile yet (cold start / unreachable).  Pick the point on the
  -- direct line enemy→tank at distance R so we still have a sensible
  -- engage target.
  if not best_mx then
    local vdx = tmx - et.mx
    local vdy = tmy - et.my
    local vlen = math.sqrt(vdx * vdx + vdy * vdy)
    if vlen > 0.5 then
      best_mx = math.floor(et.mx + (vdx / vlen) * R + 0.5)
      best_my = math.floor(et.my + (vdy / vlen) * R + 0.5)
    else
      best_mx, best_my = tmx, tmy
    end
    if best_mx < 0   then best_mx = 0   end
    if best_mx > 255 then best_mx = 255 end
    if best_my < 0   then best_my = 0   end
    if best_my > 255 then best_my = 255 end
    if not U.in_map(best_mx, best_my) then
      return nil
    end
    best_cost = cpf.estimate_cost(tmx, tmy, best_mx, best_my, boat) * 0.1
  end

  local best_deg = math.deg(math.atan(best_mx - et.mx, -(best_my - et.my))) % 360
  local shells_on_arrival = cpf.dijkstra_shells_at(cpf.KIND_NORMAL, best_mx, best_my)
                         or cpf.astar_shells_at(best_mx, best_my)

  if BRAIN_DEBUG_MODE then
    print2(string.format("  attack_tank boundary-scan: enemy@(%d,%d) R=%d → standoff (%d,%d) dij=%.1f deg=%.0f",
      et.mx, et.my, R, best_mx, best_my, best_cost, best_deg))
  end

  return best_mx, best_my, best_cost, best_cost, shells_on_arrival, scan_spots, best_deg
end

-- =========================================================================
-- evaluate_tank_standoff_ring8 — LEGACY 8-position ring scoring (preserved
-- for reference; not called from live code).
--
-- Samples 8 candidate tiles at TANK_COMBAT_STANDOFF_RANGE around the
-- target (every 45°), scores each by terrain + maneuver-ellipse danger +
-- crossfire + wall LOS, and returns the best one + its A* cost.  Same
-- structure as evaluate_pill_difficulty.
--
-- We swapped to a Manhattan-boundary-scan version (see
-- M.evaluate_tank_standoff below) that mirrors the kill_lgm engage-spot
-- picker: walks every tile on the engage-range boundary and picks the
-- one with the lowest Dijkstra cost.  Boundary scan trades the per-spot
-- ellipse/crossfire scoring for far more position candidates (~28 vs 8)
-- and shares the slate the steering layer already uses, so the chosen
-- standoff is reachable by definition rather than being "best ring spot
-- but maybe walled off."
--
-- Kept around in case we want to revisit the per-spot maneuver/crossfire
-- scoring.  Safe to delete once the boundary-scan version has been in
-- use for a while.
--
-- Returns: best_mx, best_my, best_score, path_cost, shells_on_arrival,
--          scan_spots, best_deg, or nil if no valid standoff position.
-- =========================================================================
function M.evaluate_tank_standoff_ring8(et, tmx, tmy, info, world, state)
  if BRAIN_DEBUG_MODE then
    print2(string.format("attack_tank standoff: evaluating enemy@(%d,%d) from tank@(%d,%d) R=%d",
      et.mx, et.my, tmx, tmy, C.TANK_COMBAT_STANDOFF_RANGE))
  end
  local R = C.TANK_COMBAT_STANDOFF_RANGE
  local safe_r = C.ATTACK_SAFE_RADIUS
  local stamps = ELLIPSE_STAMPS_45DEG
  local best_score = math.huge
  local best_mx, best_my = nil, nil
  local best_deg = 0
  local scan_spots = {}
  -- Hoist viz toggle: this function does both scoring (logic) and
  -- per-candidate overlay drawing. Score loop runs always; viz blocks
  -- gate on this so arg evaluation is skipped when overlay is off.
  local v_scan = BRAIN_DEBUG_MODE and viz.is_on("tank_combat_standoff_scan")

  for deg = 0, 315, 45 do
    local rad = math.rad(deg)
    local cx = et.mx + 0.5 + math.sin(rad) * R
    local cy = et.my + 0.5 - math.cos(rad) * R
    local mx = math.floor(cx)
    local my = math.floor(cy)
    if not U.in_map(mx, my) then goto next_tank_spot end

    local tt = U.ttype(mx, my)
    local passable = (C.TERRAIN_COST_LAND[tt] or 9999) < 9999 and not U.is_water(tt)
    if not passable then
      if BRAIN_DEBUG_MODE then
        print2(string.format("  attack_tank cand deg=%d @(%d,%d) SKIP: impassable tt=%d", deg, mx, my, tt))
      end
      scan_spots[#scan_spots + 1] = {
        cx = cx, cy = cy, mx = mx, my = my, deg = deg,
        has_los = false, total_score = 999, reason = "impassable",
        score_danger = 0, score_crossfire = 0, score_terrain = 0, score_approach = 0,
      }
      goto next_tank_spot
    end

    -- Wall check: need clear shot to the enemy tank from this position
    local wall_hp = PF.wall_hp_between(mx, my, et.mx, et.my)
    if wall_hp > 0 then
      if BRAIN_DEBUG_MODE then
        print2(string.format("  attack_tank cand deg=%d @(%d,%d) SKIP: wall_hp=%d", deg, mx, my, wall_hp))
      end
      scan_spots[#scan_spots + 1] = {
        cx = cx, cy = cy, mx = mx, my = my, deg = deg,
        has_los = false, total_score = 999, reason = "wall_blocked",
        score_danger = 0, score_crossfire = 0, score_terrain = 0, score_approach = 0,
      }
      goto next_tank_spot
    end

    -- ── Maneuver ellipse scan ──
    -- Oriented toward the enemy tank, same geometry as pill attack.
    local total_danger = 0
    local safe_tiles = 0
    local terrain_penalty = 0
    local max_coverage = 0
    local maneuver_tiles = {}

    local stamp = stamps and stamps[deg] or nil
    local function process_tile(sx, sy)
      if not U.in_map(sx, sy) then return end
      local d = threat.pill_at(sx, sy)
      total_danger = total_danger + d
      safe_tiles = safe_tiles + 1
      maneuver_tiles[#maneuver_tiles + 1] = { x = sx, y = sy, val = math.floor(d + 0.5) }
      local stt = U.ttype(sx, sy)
      local base_entry = world.base_at[sy * 256 + sx]
      local enemy_base = base_entry and base_entry.base
                         and base_entry.base.owner == "hostile"
      if stt == C.T_DEEPSEA or enemy_base then
        terrain_penalty = terrain_penalty + 1000
      elseif stt == C.T_BUILDING or stt == C.T_HALFBUILD
         or stt == C.T_SWAMP or stt == C.T_RIVER then
        terrain_penalty = terrain_penalty + 100
      end
      local cov = threat.coverage_at(sx, sy)
      if cov > max_coverage then max_coverage = cov end
    end

    if stamp then
      for i = 1, #stamp do
        local off = stamp[i]
        process_tile(mx + off.dx, my + off.dy)
      end
    end

    local score_danger = safe_tiles > 0 and (total_danger / safe_tiles) or 999
    local score_crossfire = max_coverage > 0 and (100 * max_coverage) or 0
    -- Approach cost: lightweight distance tiebreaker only. The A* path_cost
    -- to the winning standoff already captures the real travel cost — the
    -- standoff score should just pick the better LOCAL position, not
    -- double-count travel via the full Dijkstra cost.
    local score_approach = U.rdist(tmx, tmy, mx, my) * 2
    local score = score_danger + score_crossfire + terrain_penalty + score_approach

    scan_spots[#scan_spots + 1] = {
      cx = cx, cy = cy, mx = mx, my = my, deg = deg,
      has_los = true, total_score = score,
      score_danger = score_danger, score_crossfire = score_crossfire,
      score_terrain = terrain_penalty, score_approach = score_approach,
      maneuver_tiles = maneuver_tiles,
    }

    if BRAIN_DEBUG_MODE then
      print2(string.format("  attack_tank cand deg=%d @(%d,%d) danger=%.1f xfire=%.0f terrain=%.0f approach=%.0f total=%.0f",
        deg, mx, my, score_danger, score_crossfire, terrain_penalty, score_approach, score))
    end

    -- Overlay: color-coded candidate positions
    if v_scan and score >= best_score then
      local rel = math.min(1.0, score / math.max(1, best_score * 3))
      local cr = math.floor(255 * rel)
      local cg = math.floor(255 * (1 - rel))
      viz.rect("tank_combat_standoff_scan", cx - 0.15, cy - 0.15, cx + 0.15, cy + 0.15, cr, cg, 0, 120)
    end

    if score < best_score then
      best_score = score
      best_mx = mx
      best_my = my
      best_deg = deg
    end

    ::next_tank_spot::
  end

  if not best_mx then
    if BRAIN_DEBUG_MODE then
      print2("  attack_tank: NO valid standoff position found")
    end
    return nil
  end
  if BRAIN_DEBUG_MODE then
    print2(string.format("  attack_tank WINNER: deg=%d @(%d,%d) score=%.1f", best_deg, best_mx, best_my, best_score))
  end

  if v_scan then
    -- Overlay: mark chosen standoff with green circle + line to enemy
    viz.circle("tank_combat_standoff_scan", best_mx + 0.5, best_my + 0.5, 0.45, 0, 255, 0, 220)
    viz.line("tank_combat_standoff_scan", et.mx + 0.5, et.my + 0.5, best_mx + 0.5, best_my + 0.5, 0, 255, 0, 100)

    -- Draw ellipse outline on winner
    local best_spot = nil
    for _, s in ipairs(scan_spots) do
      if s.deg == best_deg and s.has_los then best_spot = s; break end
    end
    if best_spot then
      local edx = et.mx + 0.5 - best_spot.cx
      local edy = et.my + 0.5 - best_spot.cy
      local elen = math.sqrt(edx * edx + edy * edy)
      if elen < 0.01 then edx, edy, elen = 0, -1, 1 end
      local ux, uy = edx / elen, edy / elen
      local vx, vy = -uy, ux
      -- Same r_long source as the scoring code (was hardcoded to 4
      -- and drifted from ATTACK_SAFE_RADIUS — drawn shape now matches).
      local rl, rs = safe_r, safe_r / 3.0
      local segs = 24
      local px, py
      for i = 0, segs do
        local a = (i / segs) * 2 * math.pi
        local eu = math.cos(a) * rl
        local ev = math.sin(a) * rs
        local nx = best_spot.cx + eu * ux + ev * vx
        local ny = best_spot.cy + eu * uy + ev * vy
        if px then
          viz.line("tank_combat_standoff_scan", px, py, nx, ny, 0, 200, 0, 100)
        end
        px, py = nx, ny
      end
    end

    -- Score labels on each candidate
    for _, s in ipairs(scan_spots) do
      if s.has_los and s.total_score < 900 then
        local label = string.format("D%.0f+X%.0f+T%.0f+A%.0f=%.0f",
          s.score_danger, s.score_crossfire, s.score_terrain, s.score_approach,
          s.total_score)
        viz.text("tank_combat_standoff_scan", s.cx - 1, s.cy - 0.5, label, "topleft", 255, 0, 255, 255)
      elseif not s.has_los then
        viz.text("tank_combat_standoff_scan", s.cx, s.cy - 0.3, s.reason or "blocked", "center", 200, 0, 0, 180)
      end
    end
  end

  -- Path cost to the best standoff position. Use KIND_NORMAL then subtract
  -- 90% of danger along the traced path — equivalent to KIND_PILL's 0.1
  -- danger scale but without a dedicated slate and without set_config global
  -- state mutation. Falls back to a scaled estimate if trace returns nil.
  local path_cost
  do
    local raw = cpf.dijkstra_lookup_by_kind(cpf.KIND_NORMAL, best_mx, best_my, 0)
    if raw < 1e29 then
      local danger_adj = 0
      local path = cpf.dijkstra_trace_path_by_kind(cpf.KIND_NORMAL, best_mx, best_my)
      if path then
        for i = 1, #path, 2 do
          local px, py = path[i], path[i+1]
          local tt = U.ttype(px, py)
          local spd = C.TERRAIN_SPEED and C.TERRAIN_SPEED[tt] or 16
          if spd <= 0 then spd = 16 end
          danger_adj = danger_adj + 0.9 * threat.at(px, py) * (16 / spd)
        end
      end
      path_cost = math.max(0, raw - danger_adj)
    else
      path_cost = cpf.estimate_cost(tmx, tmy, best_mx, best_my, 0) * 0.1
    end
  end

  local shells_on_arrival = cpf.dijkstra_shells_at(KIND_NORMAL, best_mx, best_my)
                         or cpf.astar_shells_at(best_mx, best_my)

  if BRAIN_DEBUG_MODE then
    print2(string.format("  attack_tank A* to (%d,%d): path_cost=%.1f shells_arr=%s",
      best_mx, best_my, path_cost,
      shells_on_arrival and tostring(math.floor(shells_on_arrival)) or "nil"))
  end

  return best_mx, best_my, best_score, path_cost, shells_on_arrival, scan_spots, best_deg
end

-- position:   navigating to standoff, braking to stop
-- aim:        stopped at standoff, turning to face pill
-- engage:     firing at pill, monitoring armour
-- curve_away: evasive turn after taking hits
-- rush:       pill dead, drive to capture
-- disengage:  armour critical, flee

-- Walk shot_tracker.shots and update goal._on_target_fired (count of shots
-- fired during this attack whose crosshair-at-fire was on the target pill)
-- and goal._on_target_misses (shots that died without landing on the pill).
-- For each newly-detected miss, bump goal._bullets_needed by one so the
-- charge/engage swerve trigger waits for a replacement shot.
-- C.QUICK_REPAIR_ON_TAKE (2026-11-04): also records goal._on_target_land, the
-- landing tick (brain ticks) of each counted in-flight shell, for
-- quick_repair.kill_tick's T_kill. `now` stamps the list (_on_target_land_tick).
local function update_shot_accounting(goal, world, now)
  if not goal._attack_start_tick then
    goal._on_target_fired  = 0
    goal._on_target_misses = 0
    goal._on_target_land   = nil
    return
  end
  local land = C.QUICK_REPAIR_ON_TAKE and {} or nil
  -- C.PT2_FINISH_CAPTURE_LOCK: the finish path keeps each on-target shell
  -- in flight with its landing tick, so pt2_kill_lock.lua can find the
  -- kill shell and how long it has left.
  local kl_shells = (C.PT2_FINISH_CAPTURE_LOCK and goal._pt2
                     and goal._pt2.finish) and {} or nil
  local pmx, pmy = goal.mx, goal.my
  local pwx = (pmx + 0.5) * 256
  local pwy = (pmy + 0.5) * 256
  local hit_tol_wu = 384        -- death within 1.5 tiles counts as a hit
  local hit2 = hit_tol_wu * hit_tol_wu
  local fired, on_target_fired, on_target_in_flight, misses = 0, 0, 0, 0
  local last_fire_tick = nil
  -- C.SHOOT_PILL_ABORT_FIX: the hits our in-flight shells will put on each
  -- tree / wall square (square index -> shells), oldest shell first. An
  -- older shell is ahead in the lane, so it reaches the square first. Once a
  -- square has the hits it needs (tree 1, wall 5, half wall 4: the costs
  -- shot_path_obstacle_count uses), the next shell flies on through it.
  -- raw_in_flight is the count the old rule gives (every tree stops it), for
  -- the SHOOT_PILL_ABORT_FIX log line.
  local clear_hits = C.SHOOT_PILL_ABORT_FIX and {} or nil
  local raw_in_flight = 0
  for _, s in ipairs(shot_tracker.shots) do
    -- The gun's reload runs from our newest shot, in this attack or not.
    if not last_fire_tick or s.fire_tick > last_fire_tick then
      last_fire_tick = s.fire_tick
    end
    if s.fire_tick >= goal._attack_start_tick then
      -- Total shots fired during this attack (any direction).
      fired = fired + 1

      -- A shot is "on target" if its actual simulated trajectory
      -- (cpf.simulate_shot, same physics as the engine) crosses the
      -- pill tile. Stricter than the prior ray-perpendicular check —
      -- a near-miss that fires from where the trajectory would only
      -- clip the corner of an adjacent tile no longer counts.
      local sm = math.sqrt(s.step_x * s.step_x + s.step_y * s.step_y)
      local on_target = false
      local passed_clear = false   -- flew through a square an older shell clears
      local real, real_k
      local first_test_dbg = nil
      if sm > 0 then
        -- Project a target point far down the firing direction so
        -- simulate_shot traces the full trajectory's range. Round to
        -- integers — cpf_simulate_shot's binding uses luaL_checkinteger
        -- so floats from the (far/sm) scale crash the brain.
        local far = 14 * 256
        local tx_w = math.floor(s.fire_fx + s.step_x * (far / sm) + 0.5)
        local ty_w = math.floor(s.fire_fy + s.step_y * (far / sm) + 0.5)
        -- run_c7 (c6 beside_e t=675): a shell in flight that the tracker
        -- sees this tick walks on from where the engine has it
        -- (quick_repair.shell_real_walk). The sim shell from the tank at the
        -- byte direction ended one square beside pill (125,118), at
        -- (125,119), so the three shells that killed it were not counted.
        local path = s.status == "in_flight" and s.real_tick == now
                     and QR.shell_real_walk(s) or nil
        real = path
        -- run_c9 (diag_se t=698): a shell not matched this tick flies from
        -- the tank at the exact (float) fire angle, as the engine fires it.
        -- The byte direction counted a shell at 209.6 as on target, the kill
        -- lock swerved on it, and it missed by one square.
        if not path and s.tank_fx and s.tank_fy and s.angle and cpf.simulate_shot_angle then
          path = cpf.simulate_shot_angle(s.tank_fx, s.tank_fy, s.angle, cpf.SHOT_TANK, 14)
        end
        if not path then
          path = cpf.simulate_shot(s.fire_fx, s.fire_fy, tx_w, ty_w,
                                   cpf.SHOT_TANK, 14)
        end
        if path then
          local o_mx = math.floor(s.fire_fx / 256)
          local o_my = math.floor(s.fire_fy / 256)
          -- C.SHOT_CHECK_SPAWN_SQUARE (shot_lane.lua): test from the spawn
          -- square (o_mx, o_my) on, that square included. The sim path's
          -- first square is the tank's; skip it only when it is not the spawn
          -- square. A real path starts where the engine has the live shell
          -- now, a square it has already tested, so skip that one. Off: skip
          -- the spawn square wherever it comes, as before.
          local first_test = nil
          if C.SHOT_CHECK_SPAWN_SQUARE then
            first_test = real and 2 or SL.first_tested(path, o_mx, o_my)
          end
          first_test_dbg = first_test
          for ti, t in ipairs(path) do
            if t.mx == pmx and t.my == pmy then
              on_target = true
              if real then real_k = t.k end
              break
            end
            -- A tree, wall, or another live pillbox between the muzzle and
            -- the pill stops the REAL shell short, so this shot will not
            -- reach the pill even though the geometric ray crosses its tile.
            -- Don't count such a shell as on-target/in-flight — otherwise the
            -- "in-flight shells already cover the HP -> swerve" kill gate
            -- fires on shots that are actually eaten by an obstacle, leaving
            -- the pill alive. (Skip the muzzle's own tile.)
            local tested
            if first_test then tested = ti >= first_test
            else tested = (t.mx ~= o_mx or t.my ~= o_my) end
            if tested then
              local tt = U.ttype(t.mx, t.my)
              -- C.SHOT_CHECK_SPAWN_SQUARE: the spawn square's tree or wall as
              -- it stood the think before the shot (shot_tracker
              -- spawn_block_tt); the shell may have cut it down already.
              if first_test and not real and s.spawn_block_tt
                 and t.mx == o_mx and t.my == o_my
                 and tt ~= C.T_FOREST and tt ~= C.T_BUILDING and tt ~= C.T_HALFBUILD then
                tt = s.spawn_block_tt
              end
              if tt == C.T_FOREST or tt == C.T_BUILDING or tt == C.T_HALFBUILD then
                -- C.SHOOT_PILL_ABORT_FIX (BCB shakedown 20261206_014555_1,
                -- player 0, t=10072): the shell fired at 10046 was one step
                -- from the tree at (109,108) and cleared it; the shells fired
                -- at 10059 and 10072 then flew on and hit the pill at 10110
                -- and 10123. The old rule stopped all three at the tree.
                if not (clear_hits and s.status == "in_flight") then break end
                local idx = t.my * 256 + t.mx
                local need = (tt == C.T_FOREST) and 1
                             or (tt == C.T_HALFBUILD and 4 or 5)
                local got = clear_hits[idx] or 0
                if got < need then
                  clear_hits[idx] = got + 1   -- this shell lands on the square
                  break
                end
                passed_clear = true          -- older shells clear it first
              end
              local plist = world.pill_at and world.pill_at[t.my * 256 + t.mx]
              if plist then
                local hit_other = false
                for _, e in ipairs(plist) do
                  if e.pill and (e.pill.health or 0) > 0 then hit_other = true break end
                end
                if hit_other then break end
              end
            end
          end
        end
      end
      if BRAIN_DEBUG_MODE and s.status == "in_flight" and s._acct_dbg ~= tostring(on_target) .. (real and "r" or "s") then
        -- One line each time an in-flight shot's verdict or path source
        -- changes: which squares the check walked, and whether it counted.
        s._acct_dbg = tostring(on_target) .. (real and "r" or "s")
        local tl = {}
        if s._acct_path_dbg ~= false then
          local p = real or (s.tank_fx and cpf.simulate_shot_angle
                    and cpf.simulate_shot_angle(s.tank_fx, s.tank_fy, s.angle, cpf.SHOT_TANK, 14)) or {}
          for i = 1, math.min(#p, 6) do tl[#tl + 1] = string.format("%d,%d:%d", p[i].mx, p[i].my, U.ttype(p[i].mx, p[i].my) or -1) end
        end
        print2(string.format("SHOT_ACCT t=%d fire=%d tank=(%.2f,%.2f) spawn=(%.2f,%.2f) ang=%s src=%s on_target=%s passed_clear=%s first=%s spawn_tt=%s path=%s",
          now, s.fire_tick, (s.tank_fx or 0) / 256, (s.tank_fy or 0) / 256, s.fire_fx / 256, s.fire_fy / 256,
          tostring(s.angle), real and "real" or "sim", tostring(on_target), tostring(passed_clear), tostring(first_test_dbg), tostring(s.spawn_block_tt), table.concat(tl, " ")))
      end
      if on_target then
        on_target_fired = on_target_fired + 1
        if s.status == "in_flight" then
          on_target_in_flight = on_target_in_flight + 1
          if not passed_clear then raw_in_flight = raw_in_flight + 1 end
          if land or kl_shells then
            local lt = real_k and (now + real_k) or QR.shot_land_tick(s, pmx, pmy, now)
            -- run_c7: the sim says it reaches the pill; a graze still lands
            local llt = lt or QR.shot_near_tick(s, pmx, pmy, now)
            if llt and land then land[#land + 1] = llt end
            if kl_shells then kl_shells[#kl_shells + 1] = { s = s, land = llt or lt } end
          end
        elseif s.status == "dead" then
          local ddx = s.dead_fx - pwx
          local ddy = s.dead_fy - pwy
          local missed = (ddx * ddx + ddy * ddy) > hit2
          if missed then
            misses = misses + 1
            if not s._attack_handled then
              -- First detection of this miss — bump the kill budget.
              goal._bullets_needed = (goal._bullets_needed or 0) + 1
            end
          end
          s._attack_handled = true
        end
      end
    end
  end
  goal._fired               = fired
  goal._on_target_fired     = on_target_fired
  goal._on_target_in_flight = on_target_in_flight
  goal._on_target_misses    = misses
  goal._on_target_land      = land
  goal._on_target_land_tick = now
  -- run_c9: the tick of our newest shot, for the reload already counted down
  -- in quick_repair.kill_tick.
  goal._last_fire_tick      = last_fire_tick
  goal._on_target_shells      = kl_shells
  goal._on_target_shells_tick = kl_shells and now or nil
  -- C.SHOOT_PILL_ABORT_FIX: read by the shoot_pill / charge shell checks.
  goal._clear_hits             = clear_hits
  goal._clear_hits_tick        = clear_hits and now or nil
  goal._on_target_in_flight_raw = raw_in_flight
end
M._update_shot_accounting = update_shot_accounting   -- unit tests

-- C.BLITZ_SETUP_16DIR (2026-11-03): the engine moves a tank in 16 directions
-- only (tank.c: ang = utilGet16Dir(angle), then utilCalcDistance(ang)). The
-- charge turns the tank to face the aim point and drives forward, so the
-- tank travels along utilGet16Dir(facing), not along the line to the aim.
-- A setup point on the radial line (spot -> away from the pill) then puts
-- the charge on a line that misses the spot: debug session 20261103_192602
-- part 2, player 2, t=9570-9636, facing 248 moved north only and the tank
-- ended 0.5 tile right of the spot.
--
-- dir16 is utilGet16Dir (util.c) for a float angle in brads: an angle in
-- (c-8, c+8] gives c. (The Mac movement rule rounds a half sector up
-- instead; the brain cannot see that rule, so the default rule is used.)
local function dir16(a)
  a = a % 256
  if a <= 8 or a > 248 then return 0 end
  return math.ceil((a - 8) / 16) * 16
end
M._dir16 = dir16

-- Facing noise at the edge of a 16-direction sector, in brads. On the line
-- F - t*u(D) the bearing to the aim moves from near D (at the setup) to the
-- spot bearing (at the spot), so it moves TOWARD the sector edge and the
-- tank's facing lags behind it on the D side: the charge only turns when
-- |corr| > 1 (steering.lua attack_pill_steer fine taps), so it never leads
-- the aim by more than the size of one fine turn step. The knob
-- C.BLITZ_SETUP_16DIR_EDGE_BRAD (0.5) covers that step and float noise. The
-- recorded case sits 0.89 brad from the edge.

-- The setup point on the 16-direction travel line that ends on the spot the
-- charge stops at. Returns new_fx, new_fy, rec; new_fx is nil on a fallback
-- (rec.reason says why). rec carries the values the log line prints.
--
--   final spot F: the charge's first tick pulls the standoff to the
--     ATTACK_PILL_STANDOFF_CHARGE ring along the same bearing (steering.lua,
--     goal._charge_pulled). BLITZ_ENGAGE_SYNC only copies that pulled
--     standoff into the broadcast spot, so this pull is the only move. We
--     predict it here and leave the pull where it is.
--   D: dir16 of the bearing F -> planned aim. A point P = F - t*u(D) has a
--     bearing to the aim between D and that bearing (the sum of two vectors
--     lies between them), so for every t > 0 the facing from P rounds to D
--     too, and the charge travels along D all the way to F. The only risk is
--     facing noise at a sector edge (C.BLITZ_SETUP_16DIR_EDGE_BRAD): then fall back.
--   t: the setup stays on the same ring as today (setup_dist from the pill
--     centre), so the point only moves around the ring and never nearer the
--     pill. Here t is about 2.65 (the 2.25 offset plus the 0.4 pull).
--   checks: the same rules the current setup line gets in score_standoff
--     (standable land tile; no building, half-building, pillbox or hostile
--     base on the drive line to the spot), and threat.at no higher than at
--     the current setup point. A failed check keeps the current point.
function M.blitz_setup_16dir(world, goal, pcx, pcy, setup_dist, old_fx, old_fy)
  local rec = { old_fx = old_fx, old_fy = old_fy }
  local edge = C.BLITZ_SETUP_16DIR_EDGE_BRAD or 0.5
  local sfx, sfy = goal.standoff_fx, goal.standoff_fy
  if not (sfx and sfy) then rec.reason = "no_spot"; return nil, nil, rec end
  local fx, fy = sfx, sfy
  if not goal._charge_pulled then
    local dx, dy = sfx - pcx, sfy - pcy
    local d = math.sqrt(dx * dx + dy * dy)
    if d > 0.001 then
      local R2 = C.ATTACK_PILL_STANDOFF_CHARGE or 7.0
      fx, fy = pcx + dx / d * R2, pcy + dy / d * R2
    end
  end
  rec.spot_fx, rec.spot_fy = fx, fy
  local ax = goal.aim_wx and goal.aim_wx / 256.0 or goal.aim_mx or pcx
  local ay = goal.aim_wy and goal.aim_wy / 256.0 or goal.aim_my or pcy
  rec.aim_fx, rec.aim_fy = ax, ay
  local brg = U.aim_at_f(fx, fy, ax, ay) % 256
  local D = dir16(brg)
  rec.bearing, rec.D = brg, D
  if 8 - math.abs(U.adiff(D, brg)) < edge then
    rec.reason = "near_boundary"; return nil, nil, rec
  end
  local rad = D * C.TWO_PI / 256
  local ux, uy = math.sin(rad), -math.cos(rad)   -- engine: 0 = north, 64 = east
  -- P = F - t*u on the ring |P - pc| = setup_dist, t > 0.
  local wx, wy = fx - pcx, fy - pcy
  local wu = wx * ux + wy * uy
  local disc = wu * wu - (wx * wx + wy * wy) + setup_dist * setup_dist
  if disc < 0 then rec.reason = "no_ring"; return nil, nil, rec end
  local t = wu + math.sqrt(disc)
  if t <= 0.01 then rec.reason = "no_ring"; return nil, nil, rec end
  local nfx, nfy = fx - t * ux, fy - t * uy
  rec.new_fx, rec.new_fy, rec.L = nfx, nfy, t
  -- The facing from the new point must round to D as well (true by the
  -- geometry above; checked so a rounding case falls back, not drives off).
  local sbrg = U.aim_at_f(nfx, nfy, ax, ay) % 256
  rec.setup_bearing = sbrg
  if dir16(sbrg) ~= D or 8 - math.abs(U.adiff(D, sbrg)) < edge then
    rec.reason = "setup_dir_mismatch"; return nil, nil, rec
  end
  local nmx, nmy = math.floor(nfx), math.floor(nfy)
  if not U.in_map(nmx, nmy) then rec.reason = "off_map"; return nil, nil, rec end
  local tt = U.ttype(nmx, nmy)
  if U.is_water(tt) or (C.TERRAIN_COST_LAND[tt] or 9999) >= 9999 then
    rec.reason = "not_passable"; return nil, nil, rec
  end
  local smx, smy = math.floor(fx), math.floor(fy)
  local blocked = false
  if C.STANDOFF_DRIVE_PILLS and M.drive_line_blocked(world, nfx, nfy, fx, fy, smx, smy) then
    rec.reason = "drive_blocked"; return nil, nil, rec
  end
  U.line_walk(nfx, nfy, fx, fy, function(lx, ly)
    if lx == smx and ly == smy then return end  -- the spot tile itself is fine
    local wt = U.ttype(lx, ly)
    if wt == C.T_BUILDING or wt == C.T_HALFBUILD or wt == C.T_PILLBOX then
      blocked = true; return true
    end
    local be = world and world.base_at and world.base_at[ly * 256 + lx]
    if be and be.base and be.base.owner == "hostile" then
      blocked = true; return true
    end
  end)
  if blocked then rec.reason = "drive_blocked"; return nil, nil, rec end
  local th_new = threat.at(nmx, nmy)
  local th_old = threat.at(math.floor(old_fx), math.floor(old_fy))
  rec.th_new, rec.th_old = th_new, th_old
  if th_new > th_old then rec.reason = "more_danger"; return nil, nil, rec end
  return nfx, nfy, rec
end

-- Commit a soldier's blitz take from the NEGOTIATED engage spot. The squad
-- negotiation (blitz_negotiate, via M.pick_standoff) already chose this spot,
-- broadcast it as bes, and the commander approved it (no clash, shot not
-- wall-blocked) — so there is no eval-cache re-scan here. We set the standoff
-- and head to its SETUP point (offset back from the standoff, away from the
-- pill) via the shared `approach` substate, exactly like a regular non-PPT
-- take — NOT the standoff tile itself. Returns true on commit, false if no
-- spot could be resolved (caller falls back to a normal plan_position take).
-- Substates a blitz SOLDIER commits its negotiated spot from: plan_position
-- and approach. C.BLITZ_SOLDIER_SKIP_SOLO_BUILD (Andrew 2026-12-08, HELM):
-- also from its own solo take's build substates (gather_trees, detree,
-- build_walls). A soldier on the blitz pill plans its own take while it
-- negotiates and can enter gather_trees; once committed, the commit never ran
-- from there and it stalled until the 250-tick no-progress exit (arena A job
-- 4, bot1: gather_trees t=3560, bac t=3561, BLITZ_COMMIT only t=3812).
-- Off = plan_position and approach only.
function M.blitz_soldier_precommit_sub(sub)
  if sub == "plan_position" or sub == "approach" then return true end
  if C.BLITZ_SOLDIER_SKIP_SOLO_BUILD
     and (sub == "gather_trees" or sub == "detree" or sub == "build_walls") then
    return true
  end
  return false
end

local function blitz_commit_negotiated(goal, state, world, info, pmx, pmy)
  local smx, smy = state.squad_blitz_engage_mx, state.squad_blitz_engage_my
  -- No negotiated engage spot (the ellipse scan produced none) → DO NOT commit a
  -- geometric pick_standoff fallback. That fallback ignores neutral/hostile pills
  -- and lands on garbage spots (saw a soldier rejoin onto a tile wedged between
  -- two neutral pills). Bail instead so the caller runs a normal plan_position
  -- take, which scans for a real, screened spot.
  if not smx then return false end
  print2(string.format("BLITZ_COMMIT_STANDOFF t=%d pill=#%s spot=(%s,%s) float=(%s,%s) deg=%s exact=%s src=engage pill_xy=(%d,%d)",
    state.tick or 0, tostring(goal.target_id), tostring(smx), tostring(smy),
    tostring(state.squad_blitz_engage_fx), tostring(state.squad_blitz_engage_fy),
    tostring(state.squad_blitz_engage_deg), tostring(C.BLITZ_SPOT_EXACT_ORIGIN), pmx, pmy))
  local cx, cy = smx + 0.5, smy + 0.5
  -- C.BLITZ_SPOT_EXACT_ORIGIN (fix A, 2026-09-24): commit the scan's validated
  -- FLOAT point (the point the shell test and the margin ran from), not the tile
  -- centre, and its angle, so ban_current_pill_angle can ban it after a blocked
  -- replan. KEEL committed the tile centre and left _chosen_deg nil.
  local efx, efy = state.squad_blitz_engage_fx, state.squad_blitz_engage_fy
  if C.BLITZ_SPOT_EXACT_ORIGIN and efx and efy
     and math.floor(efx) == smx and math.floor(efy) == smy then
    cx, cy = efx, efy
    goal._chosen_deg = state.squad_blitz_engage_deg
  end
  goal.standoff_fx, goal.standoff_fy = cx, cy
  goal.standoff_mx, goal.standoff_my = smx, smy
  -- Aim at the wall-clear point chosen during negotiation (center or a corner that
  -- dodges the commander's shield walls); fall back to pill center when none set.
  goal.aim_mx = state.squad_blitz_aim_fx or (pmx + 0.5)
  goal.aim_my = state.squad_blitz_aim_fy or (pmy + 0.5)
  -- Same point in world units — that is the copy steering, the GO gate and the
  -- standoff sanity check read (aim_mx/aim_my get rewritten every tick by
  -- init.lua's near-edge fallback on a non-PPT take).
  goal.aim_wx = math.floor(goal.aim_mx * 256 + 0.5)
  goal.aim_wy = math.floor(goal.aim_my * 256 + 0.5)
  -- Setup point: identical to every other pill-take mode (see plan_position) —
  -- the SETUP sits at the standoff RADIUS + ATTACK_APPROACH_OFFSET from the pill,
  -- along this spot's direction. We use the ideal radius (ATTACK_PILL_STANDOFF),
  -- NOT the picked tile's distance, so the soldier's setup matches the
  -- commander's (whose standoff is the precise float arc at that radius); a
  -- tile that rounds in closer must not pull the hold point into firing range.
  local dx, dy = cx - (pmx + 0.5), cy - (pmy + 0.5)
  local dlen = math.sqrt(dx * dx + dy * dy)
  if dlen > 0.01 then
    local ux, uy = dx / dlen, dy / dlen
    local setup_dist = (C.ATTACK_PILL_STANDOFF or 7.4) + (C.ATTACK_APPROACH_OFFSET or 2.25)
    goal.approach_fx = (pmx + 0.5) + ux * setup_dist
    goal.approach_fy = (pmy + 0.5) + uy * setup_dist
    -- C.BLITZ_SETUP_16DIR: move the setup onto the 16-direction travel line
    -- that ends on the spot the charge stops at (M.blitz_setup_16dir).
    if C.BLITZ_SETUP_16DIR then
      local nfx, nfy, r = M.blitz_setup_16dir(world, goal, pmx + 0.5, pmy + 0.5,
        setup_dist, goal.approach_fx, goal.approach_fy)
      local function f2(v) return v and string.format("%.2f", v) or "-" end
      print2(string.format("BLITZ_SETUP_16DIR t=%d pill=#%s spot=(%s,%s) aim=(%s,%s) bearing=%s D=%s old=(%s,%s) new=(%s,%s) L=%s setup_bearing=%s threat=%s/%s fallback=%s",
        state.tick or 0, tostring(goal.target_id), f2(r.spot_fx), f2(r.spot_fy),
        f2(r.aim_fx), f2(r.aim_fy), f2(r.bearing), tostring(r.D),
        f2(r.old_fx), f2(r.old_fy), f2(r.new_fx), f2(r.new_fy), f2(r.L),
        f2(r.setup_bearing), tostring(r.th_new), tostring(r.th_old),
        r.reason or "none"))
      if nfx then goal.approach_fx, goal.approach_fy = nfx, nfy end
    end
    goal.approach_mx = U.mclamp(math.floor(goal.approach_fx))
    goal.approach_my = U.mclamp(math.floor(goal.approach_fy))
  else
    goal.approach_fx, goal.approach_fy = cx, cy
    goal.approach_mx, goal.approach_my = smx, smy
  end
  goal._is_ppt = false
  state.squad_blitz_engage_mx, state.squad_blitz_engage_my = smx, smy
  goal._approach_start = nil
  goal.substate = "approach"
  return true
end
M._blitz_commit_negotiated = blitz_commit_negotiated  -- for tests

-- Parallel blitz-soldier standoff OFFER (pre-commit, runs while the soldier is
-- on its normal goal). For a soldier negotiating with a commander (squad layer
-- set squad_negotiate_cmdr) but not yet committed: offer our closest valid
-- standoff for that commander's pill (pick_standoff skips state._blitz_reject)
-- + reported walk distance. On a reject (brj → _blitz_call_rejected) exclude the
-- spot and offer the next-closest (repos++). Clears offer state when not
-- negotiating. Does NOT touch the soldier's goal — that switches only on accept.
-- Pick the offered blitz standoff from a completed ellipse-scan: the best-scoring
-- (lowest total_score) spot with LOS that isn't blitz-rejected (de-confliction).
-- Returns nil if the scan has no usable spot (caller falls back to pick_standoff).
-- Pick the soldier's offered blitz standoff from the scored ellipse spots.
-- NOT the single globally-best-scored spot — that can sit on the far side of the
-- pill (16 tiles away, even next to the commander) when a near spot scores almost
-- as well. Instead: bucket scores into fixed bands (BLITZ_STANDOFF_SCORE_BUCKET
-- wide, e.g. [0,50),[50,100),…), take the band the best spot falls in as the
-- "best pool", and within that pool pick the spot CLOSEST to our tank — same
-- effective shield quality, least travel. tmx,tmy = our tank tile.
-- Aim points within a pill tile (world units, tile = 256 wu): center + 4 corners
-- inset 1 gu (so a corner shot doesn't clip the pixel edge). Same set the LOS
-- shield scan uses. Tried center-first so a clear center keeps the simplest aim.
local _AIM_OFFS = { {128,128}, {1,1}, {254,1}, {1,254}, {254,254} }

-- First aim point whose shell path from spot float (sfx,sfy) REACHES pill
-- (pmx,pmy) crossing no tile in `wallset` (packed my*256+mx — a commander's
-- broadcast bwl shield walls) and no world wall / live pill / base that stops
-- the shell (U.base_stops_tank_shell). Returns the
-- aim point as float tile coords (aim_fx, aim_fy), or nil if every aim is blocked.
local function blitz_clear_aim(sfx, sfy, pmx, pmy, wallset, world)
  local ox = math.floor(sfx * 256 + 0.5)
  local oy = math.floor(sfy * 256 + 0.5)
  local omx, omy = bit.rshift(ox, 8), bit.rshift(oy, 8)  -- spot tile: boat or land shot
  for _, a in ipairs(_AIM_OFFS) do
    local tiles = cpf.simulate_shot(ox, oy, bit.bor((bit.lshift(pmx, 8)), a[1]), bit.bor((bit.lshift(pmy, 8)), a[2]), cpf.SHOT_TANK, 0)
    if tiles then
      local blocked, reached = false, false
      for _, t in ipairs(tiles) do
        if t.mx == pmx and t.my == pmy then reached = true; break end
        if wallset and wallset[t.my * 256 + t.mx] then blocked = true; break end
        local tt = U.ttype(t.mx, t.my)
        if tt == C.T_BUILDING or tt == C.T_HALFBUILD then blocked = true; break end
        if U.base_tile_stops_tank_shell(world, t.mx, t.my, omx, omy) then blocked = true; break end
        if SM.pending_pill_at(world, t.mx, t.my) then blocked = true; break end
        local plist = world and world.pill_at and world.pill_at[t.my * 256 + t.mx]
        if plist then for _, e in ipairs(plist) do local pp = e.id and world.pills[e.id]; if pp and not pp.in_tank and (pp.health or 0) > 0 and pp.mx == t.mx and pp.my == t.my then blocked = true; break end end end
        if blocked then break end
      end
      if reached and not blocked then return pmx + a[1] / 256, pmy + a[2] / 256 end
    end
  end
  return nil
end
-- C.BLITZ_BLOCKER_PILL (Andrew, 2026-12-07): blitz_blocker.lua reads both.
M._blitz_clear_aim = blitz_clear_aim
M._BLITZ_AIM_OFFS  = _AIM_OFFS

-- When `wallset` (commander's bwl shield walls) is non-empty, a spot is eligible
-- only if it has a wall-CLEAR aim point (center or a corner) — mandatory, per the
-- "never fire through a friendly wall" rule. Returns the chosen spot AND its aim
-- point (afx,afy float, nil when no walls → take aims center as before). Returns
-- nil when no eligible spot exists (caller bails rather than picking a blocked line).
--
-- Two knobs (2026-09-24):
--   C.BLITZ_SPOT_EXACT_ORIGIN -- each spot is tested from the scan's FLOAT point
--     (s.cx,s.cy), the point the scan's shell test ran from, and the pick
--     returns that point and its angle so the commit / bes / arbiter / GO gate
--     all use it. false (KEEL) = tile centre, as before.
--   C.BLITZ_SPOT_LOS_MARGIN > 0 -- a spot is eligible only if one of its five aim
--     points passes the shell test AND the tapering line margin
--     (spot_margin.lua). The margin runs first (pure maths); a shell simulation
--     is paid only for an aim that passed it, and not at all for the scan's own
--     aim when we test from the scan's own point. 0 (KEEL) = no margin.
-- info (optional) = the think's info, for the ally rule (M.standoff_allies).
-- Returns smx, smy, afx, afy, sfx, sfy, deg -- or nil, reason. reason "margin"
-- means spots existed but the margin rejected them all (the caller must not
-- fall back to pick_standoff, which knows nothing about the margin).
local function blitz_pick_from_scan(spots, state, tmx, tmy, wallset, pmx, pmy, world, info, safe_pid)
  if not spots then return nil end
  local rej = state._blitz_reject
  local need_clear = wallset and next(wallset) ~= nil
  local margin = C.BLITZ_SPOT_LOS_MARGIN or 0
  local exact  = C.BLITZ_SPOT_EXACT_ORIGIN
  local mctx   = (margin > 0) and SM.new_ctx(world, pmx, pmy) or nil
  local n_mrej = 0
  -- Eligible spots (LOS, not rejected, and — when walling — a wall-clear aim).
  local elig = {}
  -- C.STANDOFF_NO_WATER: the target pill (for the river exception).
  local wpill = C.STANDOFF_NO_WATER and world and world.pill_at
                and M.find_pill_at(world, pmx, pmy) or nil
  for _, s in ipairs(spots) do
    if s.has_los and s.mx and not (rej and rej[U.mkey(s.mx, s.my)])
       -- C.STANDOFF_NO_WATER: no engage spot (bes) on a boat / water square.
       and not ST.skip(state, "blitz_pick", s.mx, s.my, wpill, state.goal and state.goal.target_id) then
      local sfx, sfy = s.mx + 0.5, s.my + 0.5
      if exact and s.cx and s.cy then sfx, sfy = s.cx, s.cy end
      local afx, afy
      local ok = true
      -- C.STANDOFF_DRIVE_PILLS: the soldier holds at the SETUP point (same
      -- radius as blitz_commit_negotiated) and charges to this spot on GO;
      -- a live pill, wall or hostile base on that line blocks the charge.
      if C.STANDOFF_DRIVE_PILLS then
        local pcx, pcy = pmx + 0.5, pmy + 0.5
        local dx, dy = sfx - pcx, sfy - pcy
        local dl = math.sqrt(dx * dx + dy * dy)
        if dl > 0.01 then
          local sd = (C.ATTACK_PILL_STANDOFF or 7.4) + (C.ATTACK_APPROACH_OFFSET or 2.25)
          local qx, qy = pcx + dx / dl * sd, pcy + dy / dl * sd
          local bl, bmx, bmy, what = M.drive_line_blocked(world, qx, qy, sfx, sfy, s.mx, s.my)
          if bl then
            ok = false
            if _G._PRINT2_ENABLED then
              print2(string.format("BLITZ_PICK_DRIVE_BLOCKED t=%d pill=(%d,%d) spot=(%.2f,%.2f) setup=(%.2f,%.2f) by=%s@(%d,%d)",
                state.tick or 0, pmx, pmy, sfx, sfy, qx, qy, tostring(what), bmx, bmy))
            end
          end
        end
      end
      if ok and margin > 0 then
        -- The scan shell-tested s.aim_idx from (s.cx,s.cy) with no shield walls:
        -- trust it only when we test from that same point without walls.
        local trusted = (exact and s.cx and not need_clear) and s.aim_idx or nil
        local idx, awx, awy = SM.clear_aim_margin(
          math.floor(sfx * 256 + 0.5), math.floor(sfy * 256 + 0.5),
          pmx, pmy, world, margin,
          { ctx = mctx, prefer_idx = s.aim_idx, trusted_idx = trusted,
            trusted_trees = s.aim_trees, wallset = need_clear and wallset or nil,
            site = "pick", tick = state.tick })
        if idx then afx, afy = awx / 256.0, awy / 256.0
        else ok = false; n_mrej = n_mrej + 1 end
      elseif ok and need_clear then
        afx, afy = blitz_clear_aim(sfx, sfy, pmx, pmy, wallset, world)
        ok = afx ~= nil
      elseif ok and s.aim_wx and s.aim_wy then
        -- No commander walls to dodge, so take the aim the spot scan already
        -- proved is shootable from here instead of defaulting to the centre.
        afx, afy = s.aim_wx / 256.0, s.aim_wy / 256.0
      end
      if ok then elig[#elig + 1] = { s = s, afx = afx, afy = afy, sfx = sfx, sfy = sfy } end
    end
  end
  if #elig == 0 then
    if BRAIN_DEBUG_MODE and need_clear then print2(string.format("BLITZ_PICK_SCAN t=%d NO wall-clear spot among %d (cmdr shield walls active) -> bail", state.tick or 0, #spots)) end
    if n_mrej > 0 then
      print2(string.format("BLITZ_PICK_SCAN t=%d NO spot passes the LOS margin (%.2f): %d rejected of %d -> bail",
        state.tick or 0, margin, n_mrej, #spots))
      return nil, "margin"
    end
    return nil
  end
  -- C.BLITZ_SOLDIER_SPOT_SAFETY / C.BLITZ_SPOT_RECHECK (Andrew Dec 8 2026):
  -- safe_pid set = skip the spots M.blitz_spot_unsafe calls unsafe (the
  -- ground B read fresh here).  None safe = no spot ("unsafe"): the soldier
  -- leaves the blitz.  safe_pid nil = as before.
  if safe_pid ~= nil then
    local keep, n_bad, first_txt = {}, 0, nil
    for _, e in ipairs(elig) do
      local bad, why, apid, ad, eid, ed, adj, ptxt =
        M.blitz_spot_unsafe_at(state, world, safe_pid, e.s.mx, e.s.my, e.sfx, e.sfy)
      if bad then
        n_bad = n_bad + 1
        if not first_txt and _G._PRINT2_ENABLED then
          first_txt = string.format("(%.2f,%.2f) %s", e.sfx, e.sfy,
            M.blitz_unsafe_txt(why, adj, apid, ad, eid, ed, ptxt))
        end
      else
        keep[#keep + 1] = e
      end
    end
    if n_bad > 0 and _G._PRINT2_ENABLED then
      print2(string.format("BLITZ_PICK_SAFETY t=%d pill=#%s unsafe=%d of %d first=%s",
        state.tick or 0, tostring(safe_pid), n_bad, #elig, tostring(first_txt)))
    end
    if #keep == 0 then return nil, "unsafe" end
    elig = keep
  end
  -- 2026-10-14 (Andrew, PR #510 review item 3): the ally rule and the decoy
  -- re-pick's hard rule (M.standoff_spot_level).  Keep the eligible spots of
  -- the lowest level there is; with every spot at level 1 or 2 the pick is
  -- as before.
  do
    local allies = M.standoff_allies(info, state)
    if allies or (state.goal and state.goal._hd_hard) then
      local lo_lv, n_out = 2, 0
      for _, e in ipairs(elig) do
        e.lv = M.standoff_spot_level(state, allies, pmx, pmy, e.s.mx, e.s.my, e.sfx, e.sfy)
        if e.lv < lo_lv then lo_lv = e.lv end
      end
      if lo_lv < 2 then
        local keep = {}
        for _, e in ipairs(elig) do
          if e.lv <= lo_lv then keep[#keep + 1] = e else n_out = n_out + 1 end
        end
        if n_out > 0 then
          if _G._PRINT2_ENABLED then
            print2(string.format("STANDOFF_ALLY_RULE src=blitz_pick pill=(%d,%d) ruled_out=%d of %d",
              pmx, pmy, n_out, #elig))
          end
          elig = keep
        end
      end
    end
  end
  -- The human-decoy costs (C.HUMAN_DECOY_AWARE): added to each eligible
  -- spot's score for both passes when a flag stands on this pill.
  -- HUMAN_DECOY_CAND: one row per spot only with C.HUMAN_DECOY_CAND_LOG;
  -- always one summary line after the pick.
  local n_hd = 0
  if state._human_decoy then
    local hd_rows = C.HUMAN_DECOY_CAND_LOG and _G._PRINT2_ENABLED
    for _, e in ipairs(elig) do
      local hc, hs, hb, d1, d2, d3 = M.human_decoy_cost(state, pmx, pmy, e.sfx, e.sfy)
      if hc then
        e.hd = hc
        n_hd = n_hd + 1
        if hd_rows then
          print2(string.format("HUMAN_DECOY_CAND src=blitz_pick (%d,%d) score %.1f = total_score %.1f + %s",
            e.s.mx, e.s.my, (e.s.total_score or 1e9) + hc, e.s.total_score or 1e9,
            M.human_decoy_txt(hc, hs, hb, d1, d2, d3)))
        end
      end
    end
  end
  -- Pass 1: best (lowest) score among eligible. Pass 2: closest within the band.
  local best_s
  for _, e in ipairs(elig) do local sc = (e.s.total_score or 1e9) + (e.hd or 0); if not best_s or sc < best_s then best_s = sc end end
  local band = C.BLITZ_STANDOFF_SCORE_BUCKET or 50
  local lo = math.floor(best_s / band) * band
  local hi = lo + band
  local chosen, best_d
  for _, e in ipairs(elig) do
    local sc = (e.s.total_score or 1e9) + (e.hd or 0)
    if sc >= lo and sc < hi then
      local d = (tmx and tmy) and U.rdist(tmx, tmy, e.s.mx, e.s.my) or 0
      if not best_d or d < best_d then best_d = d; chosen = e end
    end
  end
  if n_hd > 0 and _G._PRINT2_ENABLED then
    if chosen then
      local hc, hs, hb, d1, d2, d3 = M.human_decoy_cost(state, pmx, pmy, chosen.sfx, chosen.sfy)
      print2(string.format("HUMAN_DECOY_CAND src=blitz_pick pick=(%d,%d) score %.1f = total_score %.1f + hd %.1f cands=%d %s",
        chosen.s.mx, chosen.s.my, (chosen.s.total_score or 1e9) + (chosen.hd or 0),
        chosen.s.total_score or 1e9, chosen.hd or 0, n_hd,
        hc and M.human_decoy_txt(hc, hs, hb, d1, d2, d3) or "hd none"))
    else
      print2(string.format("HUMAN_DECOY_CAND src=blitz_pick pick=none cands=%d", n_hd))
    end
  end
  if not chosen then return nil end
  if BRAIN_DEBUG_MODE then
    print2(string.format("BLITZ_PICK_SCAN best_s=%.0f band=[%.0f,%.0f) elig=%d need_clear=%s margin=%.2f margin_rej=%d exact=%s -> chose=(%d,%d) float=(%.2f,%.2f) deg=%s aim=(%s,%s)",
      best_s, lo, hi, #elig, tostring(need_clear), margin, n_mrej, tostring(exact),
      chosen.s.mx, chosen.s.my, chosen.sfx, chosen.sfy, tostring(chosen.s.deg),
      chosen.afx and string.format("%.2f", chosen.afx) or "ctr",
      chosen.afy and string.format("%.2f", chosen.afy) or "ctr"))
  end
  return chosen.s.mx, chosen.s.my, chosen.afx, chosen.afy, chosen.sfx, chosen.sfy, chosen.s.deg
end

M._blitz_pick_from_scan = blitz_pick_from_scan   -- unit tests

-- C.BLITZ_REJECT_NO_SAFE_SPOT (Andrew Dec 8 2026, g06 bot1 t=3930): is a
-- blitz commander's standoff candidate UNSAFE?  Unsafe = (A or C) and B:
--   A. a live pill other than the target that is not ours (hostile or
--      neutral) has the spot in its fire range (C.PILL_FIRE_RANGE, straight);
--   B. the spot is on enemy ground: plan_position's influence term
--      s._infl_adj > 0 (cpf.influence_at < 0, the "infl 5" of
--      HUMAN_DECOY_CAND);
--   C. an enemy tank we can see (state.perc.enemy_tanks, own view) is within
--      C.BLITZ_REJECT_ENEMY_TANK_RANGE tiles (straight) of the spot.
-- C.BLITZ_STANDOFF_SAFETY_LOS (Andrew Dec 8 2026): A counts only when the
-- pill has a direct shot at the spot -- M.blitz_pill_shot_clear.
-- s = a plan_position spot (mx, my, cx, cy, _infl_adj).  Returns
-- unsafe, why ("A", "C", "AC" or nil), pill id, pill dist, tank id, tank dist,
-- and (print2 on only) the in-range pills as "id/dist/clear=yes|no@(x,y)what".

-- C.BLITZ_STANDOFF_SAFETY_LOS: can the pill at (pmx,pmy) shell the spot tile
-- (smx,smy)?  The C shell simulation (cpf.simulate_shot, SHOT_PILL: the
-- pill's own aim and range) from the pill tile centre to the spot tile
-- centre, read like standoff_clear_shot with the PILL rules: a wall
-- (T_BUILDING / T_HALFBUILD) or a live pill (any owner) in between stops it;
-- a base never does (a pill shell's owner is NEUTRAL, so the engine's
-- basesCanHit is always false: U.base_stops_pill_shell).  The shell reaches
-- the spot tile, or ends with no blocker, = clear.  No simulation = clear
-- (part A as before).  Cached per (pill, spot tile) for the tick.
-- Returns clear, blocker mx, blocker my, blocker kind ("wall" / "pill#id").
function M.blitz_pill_shot_clear(state, world, pid, p, smx, smy)
  local now = state and state.tick or 0
  local cache = state and state._bsl_cache
  if not cache or cache.tick ~= now then
    cache = { tick = now }
    if state then state._bsl_cache = cache end
  end
  local key = pid * 65536 + smy * 256 + smx
  local e = cache[key]
  if e then return e[1], e[2], e[3], e[4] end
  local ok, tiles = pcall(cpf.simulate_shot,
    p.mx * 256 + 128, p.my * 256 + 128, smx * 256 + 128, smy * 256 + 128,
    cpf.SHOT_PILL or 1, 0)
  local clear, bmx, bmy, what = true, nil, nil, nil
  if ok and tiles then
    for _, t in ipairs(tiles) do
      if t.mx == smx and t.my == smy then break end   -- reached the spot
      if not (t.mx == p.mx and t.my == p.my) then
        local tt = U.ttype(t.mx, t.my)
        if tt == C.T_BUILDING or tt == C.T_HALFBUILD then
          clear, bmx, bmy, what = false, t.mx, t.my, "wall"
          break
        end
        if U.base_stops_pill_shell() then   -- never (engine rule); kept for symmetry
          clear, bmx, bmy, what = false, t.mx, t.my, "base"
          break
        end
        local plist = world.pill_at and world.pill_at[t.my * 256 + t.mx]
        if plist then
          for _, pe in ipairs(plist) do
            local q = pe.id and world.pills[pe.id]
            if q and not q.in_tank and (q.health or 0) > 0 and q.mx == t.mx and q.my == t.my then
              clear, bmx, bmy, what = false, t.mx, t.my, "pill#" .. tostring(pe.id)
              break
            end
          end
          if not clear then break end
        end
      end
    end
  end
  cache[key] = { clear, bmx, bmy, what }
  return clear, bmx, bmy, what
end

function M.blitz_spot_unsafe(state, world, tid, s)
  if not ((s._infl_adj or 0) > 0) then return false end   -- B fails
  local fx, fy = s.cx or (s.mx + 0.5), s.cy or (s.my + 0.5)
  local a_pid, a_d
  local pr = C.PILL_FIRE_RANGE or 8
  local los = C.BLITZ_STANDOFF_SAFETY_LOS
  local ptxt
  for pid, p in pairs((world and world.pills) or {}) do
    if pid ~= tid and (p.health or 0) > 0 and not p.in_tank
       and (p.owner == "hostile" or p.owner == "neutral") then
      local dx, dy = fx - (p.mx + 0.5), fy - (p.my + 0.5)
      local d = math.sqrt(dx * dx + dy * dy)
      if d <= pr then
        local clear, bmx, bmy, what = true, nil, nil, nil
        if los then clear, bmx, bmy, what = M.blitz_pill_shot_clear(state, world, pid, p, s.mx, s.my) end
        if _G._PRINT2_ENABLED then
          local one = string.format("%s/%.1f/clear=%s", tostring(pid), d,
            not los and "n/a" or (clear and "yes" or string.format("no@(%d,%d)%s", bmx, bmy, what)))
          ptxt = ptxt and (ptxt .. "," .. one) or one
        end
        if clear and (not a_d or d < a_d) then a_pid, a_d = pid, d end
      end
    end
  end
  local c_id, c_d
  local tr = C.BLITZ_REJECT_ENEMY_TANK_RANGE or 8
  for _, et in ipairs((state.perc and state.perc.enemy_tanks) or {}) do
    local ex = et.wx and et.wx / 256 or ((et.mx or 0) + 0.5)
    local ey = et.wy and et.wy / 256 or ((et.my or 0) + 0.5)
    local dx, dy = fx - ex, fy - ey
    local d = math.sqrt(dx * dx + dy * dy)
    if d <= tr and (not c_d or d < c_d) then c_id, c_d = et.id, d end
  end
  if not (a_d or c_d) then return false, nil, nil, nil, nil, nil, ptxt end
  return true, (a_d and "A" or "") .. (c_d and "C" or ""), a_pid, a_d, c_id, c_d, ptxt
end

-- True when every candidate in `cands` is UNSAFE (M.blitz_spot_unsafe), so
-- the blitz commander gives the blitz up.  Only for a blitz commander's own
-- pre-GO take with C.BLITZ_REJECT_NO_SAFE_SPOT on; false otherwise, and
-- false when one candidate is safe (the pick then runs exactly as before).
-- One BLITZ_SPOT_UNSAFE line per unsafe candidate (print2 only).
function M.blitz_reject_no_safe_spot(state, world, goal, cands)
  if not C.BLITZ_REJECT_NO_SAFE_SPOT then return false end
  if not (goal and goal._blitz and goal._blitz_cmdr) or goal._blitz_solo
     or goal._blitz_committed then
    return false
  end
  if not cands or #cands == 0 then return false end
  local all = true
  for _, s in ipairs(cands) do
    local bad, why, pid, pd, eid, ed, ptxt = M.blitz_spot_unsafe(state, world, goal.target_id, s)
    if bad then
      if _G._PRINT2_ENABLED then
        print2(string.format("BLITZ_SPOT_UNSAFE t=%d pill=%s (%d,%d) why=%s+B infl %d pill=%s/%s tank=%s/%s in_range=[%s]",
          state.tick or 0, tostring(goal.target_id), s.mx, s.my, why, s._infl_adj or 0,
          tostring(pid), pd and string.format("%.1f", pd) or "-",
          tostring(eid), ed and string.format("%.1f", ed) or "-", ptxt or ""))
      end
    else
      all = false
    end
  end
  return all
end

-- C.BLITZ_SPOT_RECHECK / C.BLITZ_SOLDIER_SPOT_SAFETY (Andrew Dec 8 2026):
-- plan_position's influence term for tile (mx,my): -5 own ground, +5 enemy
-- ground, 0 neither (B is "> 0").
function M.blitz_infl_adj(mx, my)
  local infl = cpf.influence_at(mx, my) or 0
  if infl > 0 then return -5 elseif infl < 0 then return 5 end
  return 0
end

-- M.blitz_spot_unsafe for a spot that is not a fresh plan_position spot
-- (a soldier's scan spot or committed standoff): B is read now.  Returns the
-- blitz_spot_unsafe values plus the influence term.
function M.blitz_spot_unsafe_at(state, world, tid, mx, my, fx, fy)
  local adj = M.blitz_infl_adj(mx, my)
  local bad, why, apid, ad, eid, ed, ptxt = M.blitz_spot_unsafe(state, world, tid,
    { mx = mx, my = my, cx = fx or (mx + 0.5), cy = fy or (my + 0.5), _infl_adj = adj })
  return bad, why, apid, ad, eid, ed, adj, ptxt
end

-- The commander's spot-safety gate (review round 5, finding 8): one gate for
-- the first-pick safe filter in plan_position and the moved-spot test below.
-- Either knob turns both on.
function M.blitz_cmdr_spot_safety_on()
  return (C.BLITZ_SPOT_RECHECK or C.BLITZ_REJECT_NO_SAFE_SPOT) and true or false
end

-- Andrew Dec 8 2026 ("just test the moved spot too"): a blitz standoff that
-- passed the unsafe test at the pick can still be moved afterwards (the PPT
-- pull to the PPT_STANDOFF circle, the shield scan's winner, approach_skip's
-- run-up skip).  Test the moved spot (nfx,nfy) the same way; true = unsafe,
-- the caller drops the move and keeps the original spot (ofx,ofy).
-- Gate: M.blitz_cmdr_spot_safety_on() (C.BLITZ_SPOT_RECHECK or
-- C.BLITZ_REJECT_NO_SAFE_SPOT) for the commander, the same gate as the
-- first-pick safe filter; C.BLITZ_SOLDIER_SPOT_SAFETY for a soldier; knob off, not a blitz, solo
-- fall-back or after GO = false (old behaviour).  Log line `tag`
-- (BLITZ_PPT_PULL_UNSAFE for the pull, BLITZ_MOVED_SPOT_UNSAFE otherwise).
function M.blitz_moved_spot_unsafe(state, world, goal, tag, src, ofx, ofy, nfx, nfy)
  if not (goal and goal._blitz) or goal._blitz_solo or goal._blitz_committed then return false end
  local cmdr = goal._blitz_cmdr and true or false
  if cmdr then
    if not M.blitz_cmdr_spot_safety_on() then return false end
  elseif not C.BLITZ_SOLDIER_SPOT_SAFETY then
    return false
  end
  local nmx, nmy = U.mclamp(math.floor(nfx)), U.mclamp(math.floor(nfy))
  local bad, why, apid, ad, eid, ed, adj, ptxt =
    M.blitz_spot_unsafe_at(state, world, goal.target_id, nmx, nmy, nfx, nfy)
  if not bad then return false end
  if _G._PRINT2_ENABLED then
    print2(string.format("%s t=%d role=%s pill=#%s src=%s orig=(%.2f,%.2f) moved=(%.2f,%.2f) unsafe %s -> keep orig",
      tag, (state and state.tick) or 0, cmdr and "c" or "s", tostring(goal.target_id), tostring(src),
      ofx or -1, ofy or -1, nfx, nfy, M.blitz_unsafe_txt(why, adj, apid, ad, eid, ed, ptxt)))
  end
  return true
end

-- For PPT, pull the chosen standoff in from 7.4 to 7.0 (scan_radius) along
-- the same angle the planner picked. evaluate_pill_difficulty already laid
-- the standoff on the 7.4 circle; rescaling keeps the angle and just trims
-- the radius.  Skipped when the pulled square is water (C.STANDOFF_NO_WATER)
-- or, on a blitz, unsafe (M.blitz_moved_spot_unsafe).  Returns true when it
-- moved the standoff.
function M.ppt_pull_standoff(state, world, goal, pill, pmx, pmy, scan_radius)
  if not (goal._is_ppt and goal.standoff_fx and goal.standoff_fy) then return false end
  local cdx = goal.standoff_fx - (pmx + 0.5)
  local cdy = goal.standoff_fy - (pmy + 0.5)
  local clen = math.sqrt(cdx * cdx + cdy * cdy)
  if clen <= 0.01 then return false end
  local scale = scan_radius / clen
  local nfx = (pmx + 0.5) + cdx * scale
  local nfy = (pmy + 0.5) + cdy * scale
  -- C.STANDOFF_NO_WATER: a pull that lands on a boat / water square
  -- keeps the sweep's own (land) spot.
  if ST.skip(state, "ppt_pull", U.mclamp(math.floor(nfx)), U.mclamp(math.floor(nfy)), pill, goal.target_id) then
    return false
  end
  if M.blitz_moved_spot_unsafe(state, world, goal, "BLITZ_PPT_PULL_UNSAFE", "ppt_pull",
                               goal.standoff_fx, goal.standoff_fy, nfx, nfy) then
    return false
  end
  goal.standoff_fx = nfx
  goal.standoff_fy = nfy
  goal.standoff_mx = U.mclamp(math.floor(goal.standoff_fx))
  goal.standoff_my = U.mclamp(math.floor(goal.standoff_fy))
  return true
end

-- C.BLITZ_UNSAFE_PENALTY (Andrew Dec 8 2026: 2x for 20 s): after a blitz on
-- pill pid is given up as unsafe (commander: no safe spot; soldier: leaves
-- for an unsafe spot), this bot's pool-6 cost for the pill is multiplied by
-- BLITZ_UNSAFE_PENALTY_MULT for BLITZ_UNSAFE_PENALTY_TICKS (goals.lua, the
-- "unsafe_rej" term).  Own memory: state._blitz_unsafe_pen[pid] = expiry tick.
function M.blitz_unsafe_penalty_mark(state, pid, now)
  if not C.BLITZ_UNSAFE_PENALTY or pid == nil then return end
  state._blitz_unsafe_pen = state._blitz_unsafe_pen or {}
  state._blitz_unsafe_pen[pid] = now + (C.BLITZ_UNSAFE_PENALTY_TICKS or 1000)
end

-- "A+B infl 5 pill=7/5.0 tank=-/- in_range=[7/5.0/clear=yes]" for the logs.
function M.blitz_unsafe_txt(why, adj, apid, ad, eid, ed, ptxt)
  return string.format("%s+B infl %d pill=%s/%s tank=%s/%s in_range=[%s]", tostring(why), adj or 0,
    tostring(apid), ad and string.format("%.1f", ad) or "-",
    tostring(eid), ed and string.format("%.2f", ed) or "-", ptxt or "")
end

-- C.BLITZ_HOLD_GIVE_UP: a bot that holds in plan_position for an invite to an
-- ally's blitz gives up after SQUAD_BLITZ_NEGOTIATE_TIMEOUT_TICKS in a row,
-- unless it has an offer open on this pill (squad.update times that out). The
-- pill stays off its list for SQUAD_BLITZ_NEGOTIATE_REJECT_TICKS. True = the
-- caller clears the goal.
function M.blitz_hold_expired(state, goal, now)
  if not C.BLITZ_HOLD_GIVE_UP then return false end
  if state.squad_negotiate_pill == goal.target_id
     or not goal._hold_last or now - goal._hold_last > 25 then
    goal._hold_t0 = now
  end
  goal._hold_last = now
  if now - goal._hold_t0 < (C.SQUAD_BLITZ_NEGOTIATE_TIMEOUT_TICKS or 250) then return false end
  local till = now + (C.SQUAD_BLITZ_NEGOTIATE_REJECT_TICKS or 500)
  state._pp_blacklist = state._pp_blacklist or {}
  state._pp_blacklist[goal.target_id] = till
  state._blitz_pill_reject = state._blitz_pill_reject or {}
  state._blitz_pill_reject[goal.target_id] = till
  print2(string.format("BLITZ_HOLD_GIVE_UP t=%d pill=%s held=%d -> pick something else",
    now, tostring(goal.target_id), now - goal._hold_t0))
  return true
end

-- A blitz soldier leaves the blitz because it has no safe spot
-- (C.BLITZ_SOLDIER_SPOT_SAFETY / C.BLITZ_SPOT_RECHECK).  The existing drop-out
-- signals: no accept (our cmdr broadcast goes, the commander's roster drops
-- us next tick, as BLITZ_LEAVE) and no negotiation.  The pill is held off
-- the pool (_pp_blacklist) and off the call list (_blitz_pill_reject) for
-- PP_BLACKLIST_TICKS, so we do not rejoin at once.  The caller clears the
-- goal when it is the blitz take (or the blitz-ended check does it).
-- (M.blitz_hold_expired, below, is the give-up for a bot with no invite.)
function M.blitz_soldier_leave_unsafe(state, pid, now, where, txt)
  local hold = C.PP_BLACKLIST_TICKS or 500
  local cmdr = state.squad_blitz_accepted or state.squad_negotiate_cmdr
  if pid ~= nil then
    state._pp_blacklist = state._pp_blacklist or {}
    state._pp_blacklist[pid] = now + hold
    state._blitz_pill_reject = state._blitz_pill_reject or {}
    local old = state._blitz_pill_reject[pid]
    if not old or old < now + hold then state._blitz_pill_reject[pid] = now + hold end
  end
  print2(string.format("BLITZ_SOLDIER_LEAVE_UNSAFE t=%d pill=#%s C%s where=%s %s hold=%dt",
    now, tostring(pid), tostring(cmdr), tostring(where), tostring(txt), hold))
  state.squad_blitz_accepted   = nil
  state._blitz_commit_tick     = nil
  state.squad_negotiate_cmdr   = nil
  state.squad_negotiate_pill   = nil
  state.squad_blitz_engage_mx, state.squad_blitz_engage_my = nil, nil
  state.squad_blitz_engage_fx, state.squad_blitz_engage_fy = nil, nil
  state.squad_blitz_engage_deg = nil
  state.squad_blitz_aim_fx, state.squad_blitz_aim_fy = nil, nil
  state.squad_blitz_bd         = nil
  state.squad_blitz_in_position = nil
  state._blitz_offer_fallback  = nil
  state._blitz_offer_pill      = nil
  if cmdr then state._blitz_comm_reject = { tick = now, cmdr = cmdr, reason = "unsafe" } end
  M.blitz_unsafe_penalty_mark(state, pid, now)
end

-- C.BLITZ_SPOT_SCAN_REPOSITION (Andrew Dec 8 2026, g06 bot0 t=4055): a
-- soldier that offered (and committed) the quick pick_standoff spot because
-- its full scan was not ready keeps driving the scan. When the scan finishes
-- with a spot over 0.5 tile from the quick one, re-commit to the scan spot;
-- the new bes goes out and the commander's arbiter re-checks it as usual.
-- state._blitz_offer_fallback = { pid, mx, my } marks the quick spot (set in
-- blitz_negotiate). Not once the charge started (goal._blitz_committed), and
-- only from approach or blitz_wait. Returns "wait", "keep", "moved" or nil.
-- Review round 5 (finding 3): one blitz scan chunk per tick per pill. The
-- soldier's re-check (M.blitz_spot_recheck) and this reposition can both
-- want the scan in the same tick; the second caller gets the first one's
-- result and runs no chunk.
local function blitz_scan_chunk_once(state, world, info, tmx, tmy, pid, pill, now)
  if state._bsc_tick == now and state._bsc_pid == pid then return state._bsc_res end
  local res = M.advance_pill_eval_chunk(state, world, info, tmx, tmy, pid, pill)
  state._bsc_tick, state._bsc_pid, state._bsc_res = now, pid, res
  return res
end
M._blitz_scan_chunk_once = blitz_scan_chunk_once  -- for tests

function M.blitz_spot_reposition(state, world, info, now)
  local fb = state._blitz_offer_fallback
  if not fb then return nil end
  if not C.BLITZ_SPOT_SCAN_REPOSITION then state._blitz_offer_fallback = nil; return nil end
  local goal = state.goal
  -- Accepted but the goal has not switched to the take yet: wait.
  if not (goal and goal.kind == "attack_pill" and goal._blitz_started
          and goal.target_id == fb.pid) then return "wait" end
  local function drop(why)
    state._blitz_offer_fallback = nil
    print2(string.format("BLITZ_SPOT_REPOSITION t=%d pill=#%s quick=(%d,%d) -> keep (%s)",
      now, tostring(fb.pid), fb.mx, fb.my, why))
    return "keep"
  end
  if goal._blitz_committed then return drop("charge started") end
  -- Another path (brj replan) already moved us off the quick spot.
  if goal.standoff_mx ~= fb.mx or goal.standoff_my ~= fb.my then return drop("spot already changed") end
  local sub = goal.substate
  if sub ~= "approach" and sub ~= "blitz_wait" then return "wait" end
  local pill = world and world.pills and world.pills[fb.pid]
  if not pill then return drop("pill gone") end
  local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  local status = blitz_scan_chunk_once(state, world, info, tmx, tmy, fb.pid, pill, now)
  if status == "blacklisted" then return drop("scan blacklisted") end
  local cached = state._pill_eval_cache and state._pill_eval_cache[fb.pid]
  if not (cached and cached.spots) then return "wait" end
  local wallset
  local bwl = state.squad_blitz_accepted and ally_state.get_key(state.squad_blitz_accepted, "bwl")
  if bwl and bwl ~= "" then
    wallset = {}
    for s in string.gmatch(bwl, "%d+") do wallset[tonumber(s)] = true end
  end
  local smx, smy, aim_fx, aim_fy, spot_fx, spot_fy, spot_deg =
    blitz_pick_from_scan(cached.spots, state, tmx, tmy, wallset, pill.mx, pill.my, world, info,
                         C.BLITZ_SOLDIER_SPOT_SAFETY and fb.pid or nil)
  if not smx and smy == "unsafe" then
    -- C.BLITZ_SOLDIER_SPOT_SAFETY: the full scan has no safe spot: leave.
    -- The blitz-ended check clears the take on the next update.
    state._blitz_offer_fallback = nil
    M.blitz_soldier_leave_unsafe(state, fb.pid, now, "reposition", "no safe scan spot")
    return "left"
  end
  if not smx then return drop("scan found no spot") end
  local ofx = state.squad_blitz_engage_fx or (fb.mx + 0.5)
  local ofy = state.squad_blitz_engage_fy or (fb.my + 0.5)
  local nfx, nfy = spot_fx or (smx + 0.5), spot_fy or (smy + 0.5)
  local d = math.sqrt((nfx - ofx) ^ 2 + (nfy - ofy) ^ 2)
  if d <= 0.5 then return drop(string.format("scan spot (%.2f,%.2f) only %.2f away", nfx, nfy, d)) end
  state._blitz_offer_fallback = nil
  state.squad_blitz_engage_mx, state.squad_blitz_engage_my = smx, smy
  if C.BLITZ_SPOT_EXACT_ORIGIN then
    state.squad_blitz_engage_fx, state.squad_blitz_engage_fy = spot_fx, spot_fy
    state.squad_blitz_engage_deg = spot_deg
  else
    state.squad_blitz_engage_fx, state.squad_blitz_engage_fy = nil, nil
    state.squad_blitz_engage_deg = nil
  end
  state.squad_blitz_aim_fx, state.squad_blitz_aim_fy = aim_fx, aim_fy
  -- We leave the old spot: the wait/ready handshake starts again at the new one.
  goal._blitz_ready_since       = nil
  goal._blitz_wait_since        = nil
  goal._blitz_wait_entry        = nil
  goal._blitz_follow_logged     = nil
  state.squad_blitz_in_position = nil
  state.squad_blitz_aimed       = nil
  if C.BLITZ_BLOCKER_PILL then
    require("blitz_blocker").on_replan(goal, now)
  end
  print2(string.format("BLITZ_SPOT_REPOSITION t=%d pill=#%s C%s quick=(%.2f,%.2f) -> scan=(%.2f,%.2f) deg=%s d=%.2f sub=%s -> move",
    now, tostring(fb.pid), tostring(state.squad_blitz_accepted), ofx, ofy, nfx, nfy,
    tostring(spot_deg), d, tostring(sub)))
  blitz_commit_negotiated(goal, state, world, info, pill.mx, pill.my)
  return "moved"
end

-- C.BLITZ_SPOT_RECHECK (Andrew Dec 8 2026; g06 s1 bot1 t=4460 commander,
-- g06 s2 bot1 t=24250 soldier): while a blitz commander or committed soldier
-- drives to its standoff (approach) or waits there (blitz_wait), before GO,
-- test the spot with M.blitz_spot_unsafe (B read now) at most once per
-- BLITZ_SPOT_RECHECK_TICKS.  Unsafe:
--   commander: plan_position again with goal._bsr_safe_only (the pick keeps
--     only the safe candidates, same ranking; none safe = give the blitz up);
--   soldier: pick a safe spot from the scan and re-commit to it (the
--     commander's arbiter checks the new bes as usual), else leave
--     (M.blitz_soldier_leave_unsafe) and clear the take.
-- Returns "none" (not checked), "keep", "repick", "leave", "wait" (soldier:
-- unsafe, its scan is still running; tested again next tick).
local BSR_SUBS = { approach = true, blitz_wait = true }
function M.blitz_spot_recheck(state, world, info, goal, now)
  if not C.BLITZ_SPOT_RECHECK then return "none" end
  if not (goal and goal.kind == "attack_pill" and goal._blitz) then return "none" end
  -- Review round 5 (finding 4): out of the test (charge started, or the
  -- substate left approach / blitz_wait) ends a soldier's wait for its scan,
  -- so a later unsafe test starts a new full wait.
  if goal._blitz_solo or goal._blitz_committed or not BSR_SUBS[goal.substate] then
    goal._bsr_scan_since = nil
    return "none"
  end
  local cmdr = goal._blitz_cmdr and true or false
  if not cmdr and not (goal._blitz_started and state.squad_blitz_accepted) then return "none" end
  if not (goal.standoff_mx and goal.standoff_my) then return "none" end
  if now - (state._bsr_tick or -1e9) < (C.BLITZ_SPOT_RECHECK_TICKS or 25) then return "none" end
  state._bsr_tick = now
  local pid = goal.target_id
  local fx = goal.standoff_fx or (goal.standoff_mx + 0.5)
  local fy = goal.standoff_fy or (goal.standoff_my + 0.5)
  local bad, why, apid, ad, eid, ed, adj, ptxt =
    M.blitz_spot_unsafe_at(state, world, pid, goal.standoff_mx, goal.standoff_my, fx, fy)
  local role = cmdr and "c" or "s"
  if not bad then
    goal._bsr_scan_since = nil
    if BRAIN_DEBUG_MODE and _G._PRINT2_ENABLED then
      -- in_range: the enemy pills in fire range and whether their shell
      -- reaches the spot (clear=no@(x,y)wall = a wall makes it safe;
      -- blitz_safety_S4 checks this on T).
      print2(string.format("BLITZ_SPOT_RECHECK t=%d role=%s pill=#%s sub=%s spot=(%.2f,%.2f) safe infl %d in_range=[%s] -> keep",
        now, role, tostring(pid), tostring(goal.substate), fx, fy, adj or 0, ptxt or ""))
    end
    return "keep"
  end
  local head = string.format("BLITZ_SPOT_RECHECK t=%d role=%s pill=#%s sub=%s spot=(%.2f,%.2f) unsafe %s",
    now, role, tostring(pid), tostring(goal.substate), fx, fy,
    M.blitz_unsafe_txt(why, adj, apid, ad, eid, ed, ptxt))
  if cmdr then
    -- Review round 4 (finding 9): the same rule as the human-decoy re-pick
    -- (repick_allowed): a PPT take re-picks in approach only, so a
    -- commander waiting for GO by its built shield walls (blitz_wait) does
    -- not leave them; a ping-suicide take never re-picks. It keeps its spot.
    if not repick_allowed(goal) then
      print2(head .. string.format(" -> keep (no re-pick: %s)",
        goal._ping_suicide and "ping_suicide" or "ppt_walls"))
      return "keep"
    end
    print2(head .. " -> repick")
    reset_to_plan_position(state, goal)
    goal._bsr_safe_only = true
    return "repick"
  end
  -- Soldier: a safe spot from the scan, or leave.
  -- Review round 4 (finding 16): only a scan inside its TTL is used. With
  -- none (a quick-spot soldier, or an old one), the soldier keeps its spot
  -- and the scan runs (one chunk per tick); the re-check runs again next
  -- tick, up to BLITZ_SPOT_PENDING_MAX_TICKS (the same longest wait for a
  -- scan as the offer); then, or with the scan blacklisted, it leaves.
  local pill = world and world.pills and pid and world.pills[pid]
  local smx, smy, aim_fx, aim_fy, spot_fx, spot_fy, spot_deg
  if pill and info and info.tankx then
    local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
    local function fresh()
      local c = state._pill_eval_cache and state._pill_eval_cache[pid]
      if c and c.spots and (c.tick == nil or now - c.tick <= _PILL_EVAL_CACHE_TTL) then return c end
      return nil
    end
    local cached = fresh()
    if not cached then
      local res = blitz_scan_chunk_once(state, world, info, tmx, tmy, pid, pill, now)
      cached = fresh()
      if not cached and res ~= "blacklisted" then
        goal._bsr_scan_since = goal._bsr_scan_since or now
        if now - goal._bsr_scan_since < (C.BLITZ_SPOT_PENDING_MAX_TICKS or 30) then
          state._bsr_tick = nil   -- test again next tick, while the scan runs
          if _G._PRINT2_ENABLED then
            print2(string.format("%s -> wait for scan (%s, %dt)", head, tostring(res), now - goal._bsr_scan_since))
          end
          return "wait"
        end
      end
    end
    goal._bsr_scan_since = nil
    if cached and cached.spots then
      local wallset
      local bwl = ally_state.get_key(state.squad_blitz_accepted, "bwl")
      if bwl and bwl ~= "" then
        wallset = {}
        for w in string.gmatch(bwl, "%d+") do wallset[tonumber(w)] = true end
      end
      smx, smy, aim_fx, aim_fy, spot_fx, spot_fy, spot_deg =
        blitz_pick_from_scan(cached.spots, state, tmx, tmy, wallset, pill.mx, pill.my, world, info, pid)
    end
  end
  if not smx then
    print2(head .. " -> leave")
    M.blitz_soldier_leave_unsafe(state, pid, now, "recheck", "no safe spot")
    clear_attack_goal(state, "blitz: soldier spot unsafe, no safe spot (leave)")
    return "leave"
  end
  print2(string.format("%s -> repick (%.2f,%.2f)", head,
    spot_fx or (smx + 0.5), spot_fy or (smy + 0.5)))
  state._blitz_offer_fallback = nil
  state.squad_blitz_engage_mx, state.squad_blitz_engage_my = smx, smy
  if C.BLITZ_SPOT_EXACT_ORIGIN then
    state.squad_blitz_engage_fx, state.squad_blitz_engage_fy = spot_fx, spot_fy
    state.squad_blitz_engage_deg = spot_deg
  else
    state.squad_blitz_engage_fx, state.squad_blitz_engage_fy = nil, nil
    state.squad_blitz_engage_deg = nil
  end
  state.squad_blitz_aim_fx, state.squad_blitz_aim_fy = aim_fx, aim_fy
  -- We leave the old spot: the wait/ready handshake starts again at the new one.
  goal._blitz_ready_since       = nil
  goal._blitz_wait_since        = nil
  goal._blitz_wait_entry        = nil
  goal._blitz_follow_logged     = nil
  state.squad_blitz_in_position = nil
  state.squad_blitz_aimed       = nil
  if C.BLITZ_BLOCKER_PILL then
    require("blitz_blocker").on_replan(goal, now)
  end
  -- squad_blitz_engage_mx = smx was set above, so this commit always takes
  -- (it fails only with no engage spot). Review round 5 (finding 4).
  blitz_commit_negotiated(goal, state, world, info, pill.mx, pill.my)
  return "repick"
end

-- C.BLITZ_COMMANDER_JOIN_BLOCKER (Andrew Dec 8 2026): a blitz commander
-- plans its standoff as a solo take, before any soldier commits, so its
-- plan had no blocker search (PT2_STANDOFF_FIRST_BLOCKER runs only on a
-- take of 2+ tanks). Andrew: the commander does not plan its standoff
-- again when the first soldier joins, "but it can nudge the same amount as
-- soldiers do to get a better blocker if it wants".
-- So, once per blitz, when the take becomes 2+ tanks (goal._pt2_blitz2)
-- while the commander drives to its standoff (approach) or waits there
-- (blitz_wait), before GO: only the blocker search (pt2_attack
-- .cmdr_join_search), at the standoff now and up to 2 degrees each side on
-- the same ring, with the carried pills. Found: that point and its plan
-- with the pill drop are the take's (a moved point first passes the
-- moved-spot test, M.blitz_moved_spot_unsafe; unsafe = keep). None: the
-- standoff and plan stay as they are (no new take, no fallback replan).
-- Returns "none" (not run), "keep" or "adopt".
local CJ_SUBS = { approach = true, blitz_wait = true }
function M.blitz_cmdr_join_blocker(state, world, info, goal, now)
  if not (C.BLITZ_COMMANDER_JOIN_BLOCKER and C.PT2_STANDOFF_FIRST_BLOCKER
          and C.PILLTAKE_V2_EVALUATOR) then return "none" end
  if not (goal and goal.kind == "attack_pill" and goal._blitz and goal._blitz_cmdr) then return "none" end
  if goal._blitz_solo or goal._blitz_committed or not CJ_SUBS[goal.substate] then return "none" end
  if not goal._pt2_blitz2 then return "none" end
  if goal._cj_sfb_done ~= nil and goal._cj_sfb_done == goal.target_id then return "none" end
  if not (goal._is_ppt and goal._pt2 and goal._shield_scan and goal._shield_scan.pt2)
     or goal._shield_scan_pending then return "none" end
  local pill = world and world.pills and goal.target_id and world.pills[goal.target_id]
  if not pill then return "none" end
  -- once per blitz, also when the search below is cut by the tick budget
  goal._cj_sfb_done = goal.target_id
  local pn = info and info.player_number
  local function line(what)
    if _G._PRINT2_ENABLED then
      print2(string.format("PT2_SFB t=%d p=%s why=commander_join pill=#%s sub=%s so=(%.2f,%.2f) %s",
        now, tostring(pn), tostring(goal.target_id), tostring(goal.substate),
        goal.standoff_fx or -1, goal.standoff_fy or -1, what))
    end
  end
  local _pa = require("pt2_attack")
  local ok, job, why = pcall(_pa.cmdr_join_search, state, goal, info, world, pill, now)
  if not ok then
    local msg = tostring(job)
    if msg:find("tick_budget_exceeded", 1, true) then error(job, 0) end
    print("[pt2] commander join blocker search error, plan kept: " .. msg)
    line("res=error -> keep")
    return "keep"
  end
  if not job then
    line("res=" .. tostring(why) .. " -> keep")
    return "keep"
  end
  local fin = job.fin
  local pmx, pmy = pill.mx, pill.my
  local ofx = goal.standoff_fx or (goal.standoff_mx + 0.5)
  local ofy = goal.standoff_fy or (goal.standoff_my + 0.5)
  local moved = math.abs(fin.cx - ofx) > 0.01 or math.abs(fin.cy - ofy) > 0.01
  -- the moved point gets the same test as the PPT pull and the shield winner
  if moved and M.blitz_moved_spot_unsafe(state, world, goal, "BLITZ_MOVED_SPOT_UNSAFE",
       "commander_join", ofx, ofy, fin.cx, fin.cy) then
    line(string.format("res=ok new=(%.2f,%.2f) unsafe -> keep", fin.cx, fin.cy))
    return "keep"
  end
  -- the trees for the new plan's walls and pill drop: short = keep the plan
  -- (at the standoff a short take builds nothing at all)
  local pots = {}
  for i, q in ipairs(fin.plan or {}) do pots[i] = { pt2_kind = q.kind } end
  local trees_needed = _pa.plan_trees(pots)
  if (info.trees or 0) < trees_needed then
    line(string.format("res=ok trees=%d/%d -> keep", info.trees or 0, trees_needed))
    return "keep"
  end
  -- C.BLOCKER_MIN_LANE_BRAD, as for the shield winner: a narrow lane = keep
  local off = shield.fire_aim(fin.aim_idx or 1)
  local awx = bit.lshift(pmx, 8) + math.floor(off[1] * 256)
  local awy = bit.lshift(pmy, 8) + math.floor(off[2] * 256)
  local mlb = C.BLOCKER_MIN_LANE_BRAD or 0
  if mlb > 0 then
    local lok = M.aim_lane_wide(math.floor(fin.cx * 256 + 0.5), math.floor(fin.cy * 256 + 0.5),
                                pmx, pmy, world, awx, awy, mlb)
    if not lok then
      line(string.format("res=ok new=(%.2f,%.2f) lane narrow -> keep", fin.cx, fin.cy))
      return "keep"
    end
  end
  local sscan = _pa.cmdr_join_commit(job)
  if not (sscan and sscan.best) then
    line("res=ok commit=none -> keep")
    return "keep"
  end
  local w = sscan.best
  sscan.created_tick = now
  if sscan.num_pill_blockers == nil then sscan.num_pill_blockers = job.a.npb end
  goal._shield_scan = sscan
  line(string.format("res=ok new=(%.2f,%.2f) deg=%.1f moved=%s plan=%d -> adopt",
    w.cx, w.cy, w.deg or -1, tostring(moved), #(fin.plan or {})))
  goal.standoff_mx, goal.standoff_my = w.mx, w.my
  goal.standoff_fx, goal.standoff_fy = w.cx, w.cy
  goal._chosen_deg = w.deg
  goal._scan_tick = now
  goal.aim_mx, goal.aim_my = pmx + off[1], pmy + off[2]
  goal.aim_wx, goal.aim_wy = awx, awy
  goal.aim_idx = fin.aim_idx or 1
  if moved then
    -- the approach point on the new bearing, or v2's hold point (as the
    -- shield winner's adopt in plan_position)
    local dxn, dyn = w.cx - (pmx + 0.5), w.cy - (pmy + 0.5)
    local dn = math.sqrt(dxn * dxn + dyn * dyn)
    if dn > 0.01 then
      goal.approach_fx = w.cx + dxn / dn * C.ATTACK_APPROACH_OFFSET
      goal.approach_fy = w.cy + dyn / dn * C.ATTACK_APPROACH_OFFSET
    end
    if sscan.hold and sscan.hold.safe then
      goal.approach_fx, goal.approach_fy = sscan.hold.fx, sscan.hold.fy
    end
    goal.approach_mx = U.mclamp(math.floor(goal.approach_fx))
    goal.approach_my = U.mclamp(math.floor(goal.approach_fy))
    if C.BLITZ_BLOCKER_PILL then
      require("blitz_blocker").on_replan(goal, now)
    end
  end
  -- parked at the old plan: back to approach, so the arrival builds the new
  -- plan (its pill drop); the wait/ready handshake starts again
  if goal.substate == "blitz_wait" then
    goal.substate = "approach"
    goal._blitz_ready_since       = nil
    goal._blitz_wait_since        = nil
    goal._blitz_wait_entry        = nil
    goal._blitz_follow_logged     = nil
    state.squad_blitz_in_position = nil
    state.squad_blitz_aimed       = nil
  end
  return "adopt"
end

function M.blitz_negotiate(state, world, info, now)
  local cmdr = state.squad_negotiate_cmdr
  if not cmdr or state.squad_blitz_accepted then
    if not state.squad_blitz_accepted then
      state.squad_blitz_engage_mx, state.squad_blitz_engage_my = nil, nil
      state.squad_blitz_engage_fx, state.squad_blitz_engage_fy = nil, nil
      state.squad_blitz_engage_deg = nil
      state.squad_blitz_aim_fx, state.squad_blitz_aim_fy = nil, nil
      state.squad_blitz_bd = nil
      state._blitz_reject = nil
      state.squad_blitz_repos = nil
    else
      -- Committed (accepted): keep bd LIVE — cost from our MOVING position to the
      -- committed standoff — so the commander's progress-based blitz_wait timeout
      -- can see us closing when its own perception can't reach us. The commander
      -- measures visible soldiers itself every tick (free), so this broadcast is
      -- only a coarse FALLBACK for when we're out of its sight: refresh slowly
      -- (≤ REFRESH_TICKS) and only re-store on a ≥1-tile change to avoid /info
      -- spam. EXCEPTION: if the commander is directly asking where we are (bwq,
      -- sent ~1s before it would give up), answer immediately this tick.
      local goal = state.goal
      if goal and goal.kind == "attack_pill" and goal.standoff_mx
         and not state.squad_blitz_aimed then
        local force = false
        local cpn = state.squad_blitz_accepted
        if cpn then
          local q = ally_state.get_key(cpn, "bwq")
          if q ~= "" and tonumber(q) == goal.target_id then
            if state._blitz_query_ack ~= q then state._blitz_query_ack = q; force = true end
          else
            state._blitz_query_ack = nil
          end
        end
        if force or (now - (state._blitz_bd_refresh_tick or -100000)) >= (C.SQUAD_BLITZ_BD_REFRESH_TICKS or 500) then
          state._blitz_bd_refresh_tick = now
          local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
          local nbd = math.floor((cpf.estimate_cost(tmx, tmy, goal.standoff_mx, goal.standoff_my, 0) or 0) + 0.5)
          if force or not state.squad_blitz_bd or math.abs(nbd - state.squad_blitz_bd) >= 1 then
            state.squad_blitz_bd = nbd
          end
        end
      end
      -- Committed on a quick spot: move to the full scan's spot once it is ready.
      if state._blitz_offer_fallback then M.blitz_spot_reposition(state, world, info, now) end
    end
    if not state.squad_blitz_accepted then state._blitz_offer_fallback = nil end
    state._blitz_spot_pending = nil
    state._blitz_negotiate_scan = nil  -- not negotiating → drop the scan viz
    state._blitz_offer_pill = nil
    return
  end
  local pid  = state.squad_negotiate_pill
  local pill = pid and world and world.pills and world.pills[pid] or nil
  if not pill then return end
  -- Hold a STABLE offer to avoid flooding the /info bus. The offered standoff
  -- (bes) and walk distance (bd) ride the event-driven state slate, which
  -- re-broadcasts whenever it changes — and bd = cost(our MOVING position ->
  -- standoff) drifts every tick, so recomputing the offer each tick would
  -- re-broadcast continuously. Only (re)compute when we have no offer yet for
  -- this pill, the pill changed, or the commander rejected our spot (repick).
  -- Also bust the hold when the commander's shield walls (bwl) change since our
  -- offer — a spot picked before the walls appeared may now shoot through one, so
  -- re-pick a wall-clear spot+aim.
  if state.squad_blitz_engage_mx ~= nil
     and state._blitz_offer_pill == pid
     and state._blitz_offer_bwl == (ally_state.get_key(cmdr, "bwl") or "")
     and not state._blitz_call_rejected then
    return
  end
  -- Recompute the FULL standoff scoring (the ellipse scan) for this pill so the
  -- soldier offers the best BUCKET spot — same scoring the commander/PPT uses —
  -- not just the nearest orbit tile. Drive the chunked detailed scan (shared
  -- cache) and pick from its scored spots; stash them for the one-frame viz
  -- (blitz_negotiate_scan). Fall back to pick_standoff until the scan completes.
  local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  local scan_status = M.advance_pill_eval_chunk(state, world, info, tmx, tmy, pid, pill)
  local cached = state._pill_eval_cache and state._pill_eval_cache[pid]
  -- Commander's shield walls (broadcast bwl only while it's in build_walls): route
  -- our engage spot + aim point AROUND them so our shell never strikes a friendly wall.
  local wallset
  local bwl = cmdr and ally_state.get_key(cmdr, "bwl")
  if bwl and bwl ~= "" then
    wallset = {}
    for s in string.gmatch(bwl, "%d+") do wallset[tonumber(s)] = true end
  end
  local walls_active = wallset and next(wallset) ~= nil
  local smx, smy, aim_fx, aim_fy, spot_fx, spot_fy, spot_deg, nospot_why
  local scan_ready = cached and cached.spots
  if scan_ready then
    smx, smy, aim_fx, aim_fy, spot_fx, spot_fy, spot_deg = blitz_pick_from_scan(cached.spots, state, tmx, tmy, wallset, pill.mx, pill.my, world, info,
                                                                                C.BLITZ_SOLDIER_SPOT_SAFETY and pid or nil)
    if not smx then nospot_why = smy end   -- "margin" when the LOS margin rejected every spot; "unsafe" (BLITZ_SOLDIER_SPOT_SAFETY)
    if BRAIN_DEBUG_MODE then
      state._blitz_negotiate_scan = { spots = cached.spots, mx = pill.mx, my = pill.my,
                                      pill = pid, cmdr = cmdr,
                                      best_deg = cached.best_spot and cached.best_spot.deg }
    end
  end
  -- Fall back to pick_standoff only when the scan isn't ready yet OR there are no
  -- shield walls to dodge. If the commander IS walling and a READY scan found no
  -- wall-clear spot, do NOT fall back (pick_standoff ignores the walls) — bail via
  -- the no-spot path so we never commit a spot whose only shot crosses a friendly wall.
  -- Same for the LOS margin (C.BLITZ_SPOT_LOS_MARGIN): pick_standoff knows
  -- nothing about it, so a ready scan whose spots all failed the margin bails.
  -- C.BLITZ_SPOT_WAIT_FOR_SCAN (Andrew Dec 8 2026, g06 bot0 t=4055): while
  -- the full scan is not ready, offer NO spot (no bes, no bd). We still
  -- broadcast cmdr + sqst "nego", so the commander holds us as pending (not
  -- accepted, not rejected) until the spot arrives. After
  -- BLITZ_SPOT_PENDING_MAX_TICKS, or when the scan is blacklisted (it will
  -- never finish), offer the quick spot as before; BLITZ_SPOT_SCAN_REPOSITION
  -- then moves us to the scan spot once the scan finishes.
  if scan_ready then
    state._blitz_spot_pending = nil
  elseif C.BLITZ_SPOT_WAIT_FOR_SCAN and scan_status ~= "blacklisted" then
    local pend = state._blitz_spot_pending
    if not (pend and pend.pid == pid and pend.cmdr == cmdr) then
      pend = { pid = pid, cmdr = cmdr, since = now }
      state._blitz_spot_pending = pend
      local sw = state._pill_eval_progress and state._pill_eval_progress[pid]
      print2(string.format("BLITZ_SPOT_PENDING t=%d pill=#%s C%s scan=%s deg=%s -- full scan not ready, no offer yet (wait up to %dt)",
        now, tostring(pid), tostring(cmdr), tostring(scan_status),
        tostring(sw and sw.deg_cursor), C.BLITZ_SPOT_PENDING_MAX_TICKS or 30))
    end
    if (now - pend.since) < (C.BLITZ_SPOT_PENDING_MAX_TICKS or 30) then
      state.squad_blitz_engage_mx, state.squad_blitz_engage_my = nil, nil
      state.squad_blitz_engage_fx, state.squad_blitz_engage_fy = nil, nil
      state.squad_blitz_engage_deg = nil
      state.squad_blitz_aim_fx, state.squad_blitz_aim_fy = nil, nil
      state.squad_blitz_bd = nil
      state._blitz_offer_pill = nil
      return
    end
    if not pend.timed_out then
      pend.timed_out = true
      print2(string.format("BLITZ_SPOT_PENDING_TIMEOUT t=%d pill=#%s C%s waited %dt -- offering the quick spot",
        now, tostring(pid), tostring(cmdr), now - pend.since))
    end
  end
  local used_quick = false
  if not smx and not (scan_ready and (walls_active or nospot_why == "margin" or nospot_why == "unsafe")) then
    smx, smy = M.pick_standoff(world, info, pill, state)
    spot_fx, spot_fy, spot_deg = nil, nil, nil   -- tile centre, no scan angle
    used_quick = (smx ~= nil) and not scan_ready   -- the scan may still give a better spot
    -- C.BLITZ_SOLDIER_SPOT_SAFETY: the quick spot is the only candidate.
    if smx and C.BLITZ_SOLDIER_SPOT_SAFETY then
      local bad, why, apid, ad, eid, ed, adj, ptxt = M.blitz_spot_unsafe_at(state, world, pid, smx, smy)
      if bad then
        nospot_why = "unsafe"
        if _G._PRINT2_ENABLED then
          print2(string.format("BLITZ_PICK_SAFETY t=%d pill=#%s quick=(%d,%d) %s",
            now, tostring(pid), smx, smy, M.blitz_unsafe_txt(why, adj, apid, ad, eid, ed, ptxt)))
        end
        smx, smy, used_quick = nil, nil, false
      end
    end
  end
  if not smx and nospot_why == "unsafe" then
    -- C.BLITZ_SOLDIER_SPOT_SAFETY: no safe spot for this blitz: leave it.
    M.blitz_soldier_leave_unsafe(state, pid, now, "pick", scan_ready and "no safe scan spot" or "quick spot unsafe")
    return
  end
  if not smx then
    -- No appropriate standoff spot for this blitz pill: reject it for ~30s so the
    -- join discount / join-scan stop re-picking it, drop the negotiation, and
    -- stamp a comm-line "no-spot" decline so the (often one-tick) reject shows.
    state.squad_blitz_engage_mx = nil
    state.squad_blitz_engage_fx, state.squad_blitz_engage_fy = nil, nil
    state.squad_blitz_engage_deg = nil
    state._blitz_pill_reject = state._blitz_pill_reject or {}
    state._blitz_pill_reject[pid] = now + (C.SQUAD_BLITZ_NOSPOT_REJECT_TICKS or 1500)
    state._blitz_comm_reject = { tick = now, cmdr = cmdr, reason = "nospot" }
    state.squad_negotiate_cmdr = nil
    state.squad_negotiate_pill = nil
    state.squad_blitz_bd = nil
    print2(string.format("BLITZ_NOSPOT t=%d pill=%s C%s — reject %dt", now, tostring(pid), tostring(cmdr), C.SQUAD_BLITZ_NOSPOT_REJECT_TICKS or 1500))
    return
  end
  state.squad_blitz_engage_mx, state.squad_blitz_engage_my = smx, smy
  -- Fix A (C.BLITZ_SPOT_EXACT_ORIGIN): keep the scan's validated float point and
  -- angle. bes, the arbiter, the commit and the GO gate read them. nil (KEEL, or
  -- a pick_standoff fallback) = the tile centre as before.
  if C.BLITZ_SPOT_EXACT_ORIGIN then
    state.squad_blitz_engage_fx, state.squad_blitz_engage_fy = spot_fx, spot_fy
    state.squad_blitz_engage_deg = spot_deg
  else
    state.squad_blitz_engage_fx, state.squad_blitz_engage_fy = nil, nil
    state.squad_blitz_engage_deg = nil
  end
  state.squad_blitz_aim_fx, state.squad_blitz_aim_fy = aim_fx, aim_fy   -- wall-clear aim (nil = aim pill center)
  state._blitz_offer_pill = pid   -- mark the offer as made for this pill (hold it)
  state._blitz_offer_bwl = bwl or ""   -- commander's wall set we validated against (busts hold on change)
  -- Quick spot offered: blitz_spot_reposition moves us to the scan spot later.
  state._blitz_offer_fallback = used_quick and { pid = pid, mx = smx, my = smy } or nil
  state.squad_blitz_bd = math.floor((cpf.estimate_cost(tmx, tmy, smx, smy, 0) or 0) + 0.5)
  if state._blitz_call_rejected
     and (now - (state._blitz_repick_tick or -100000)) >= (C.SQUAD_BLITZ_REPICK_GAP or 30) then
    state._blitz_reject = state._blitz_reject or {}
    state._blitz_reject[U.mkey(smx, smy)] = true
    state._blitz_repick_tick = now
    state.squad_blitz_repos = (state.squad_blitz_repos or 0) + 1
  end
end

-- Tanks committed to the CURRENT blitz (self + partners). A SOLDIER is always
-- >= 2 (its commander + itself). A COMMANDER is 1 + its committed soldiers. A
-- non-blitz / solo take is 1. Used to relax solo-only caution (detree, low
-- armour) once an ally is actually committed to help on the take.
local function blitz_tank_count(goal, state, info)
  if not (goal and goal._blitz) then return 1 end
  -- Soldier: only a COMMITTED soldier (read the commander's bac → squad_blitz_accepted)
  -- counts as a real 2-tank blitz. While still negotiating (offered, awaiting bac)
  -- we're not a member yet — fall through so we don't claim 2-tank caution exemptions.
  if state.squad_role == "s" and state.squad_blitz_accepted then return 2 end
  local total = squad.blitz_ready_status(state, state.tick or 0, info.player_number or -1, info)
  return 1 + (total or 0)
end

-- CONTESTED TAKE (2026-09-05, C.BLITZ_CONTESTED_ALL_SUICIDERS): commander-only.
-- If a live hostile tank is sitting within C.BLITZ_CONTESTED_RANGE tiles of the
-- pill we are taking, the take is CONTESTED and C.BLITZ_CONTESTED_SUICIDERS (1)
-- of the party go in as temporary pill_suiciders, regardless of
-- BLITZ_MIN_SUICIDERS. squad.blitz_designate_contested picks them (soldiers
-- first, the commander only if they cannot cover it) and reports back a MODE:
--   "done"  any party of 2 or more. Terminal: nothing re-checks after it, so
--           a party that grows later designates nothing more.
--   "solo"  no party at all (a solo take). Designates nothing and latches
--           nothing, so a soldier that joins later still gets the rule.
-- Called at BOTH GO sites, and again on the commander's replans while the take
-- is live so an enemy that arrives AFTER GO still flips the party. The latch is
-- the mode itself on the goal (`_blitz_contested_mode`), so the designation
-- happens at most once per take and dies with the goal; expiry of the
-- designations themselves is unchanged.
local function blitz_contested_check(goal, state, world, info, now)
  if not C.BLITZ_CONTESTED_ALL_SUICIDERS then return end
  if goal._blitz_contested_mode then return end
  local pid = goal.target_id
  if not pid then return end
  local p = world and world.pills and world.pills[pid]
  local pmx = (p and p.mx) or goal.mx
  local pmy = (p and p.my) or goal.my
  if not (pmx and pmy) then return end
  local epn, edist = squad.blitz_contested_enemy(state, pmx, pmy)
  if not epn then return end
  local n, mode, party = squad.blitz_designate_contested(
    state, info, now, pid, epn, edist)
  -- Solo: no party to designate, and no latch either -- ask again next replan.
  if mode == "solo" then return end
  goal._blitz_contested_mode = mode
  -- Kept on the goal so every blitz panel / DECISION line that shows the quorum
  -- or the suicider count can show contested{...} beside it.
  goal._blitz_contested = { pn = epn, dist = edist, tick = now, mode = mode,
                            party = party, n = n }
end

-- ── "Blitz only when hit" (BLITZ_SWERVE_ONLY_WHEN_HIT) ────────────────────
-- (blitz_party_count is defined near mark_kill_pickup, which also uses it.)
-- True when a committed blitzer should HOLD its proactive swerves: the mode is
-- on, >= MIN blitzers are on this pill, we are still UNDAMAGED (armour has not
-- dropped below the value we committed with -- ANY hit ends the hold), and we
-- are not a pill_suicider (that path is strictly stronger and is checked first
-- at every gated site).  The party count is recomputed ONCE PER TICK (cached
-- across the several calls within a tick) -- cheap (one <=15-slot ally scan),
-- and only while committed + mode on. A 50-tick cache was too stale: a blitzer
-- that committed early would miss a late joiner and still see party<MIN when the
-- pill dies (e.g. bot2 committed t=20, bot1 t=475, pill died t=479 -> bot2's
-- 470-tick recount saw only 2 and peeled). Per-tick keeps every member current.
local function blitz_commit_hold(goal, state, info, now)
  if not (C.BLITZ_SWERVE_ONLY_WHEN_HIT and goal._blitz_committed) then return false end
  if goal._blitz_party_tick ~= now then
    goal._blitz_party      = blitz_party_count(state, now, info.player_number or -1, goal.target_id)
    goal._blitz_party_tick = now
  end
  return (goal._blitz_party or 0) >= (C.BLITZ_ONLY_WHEN_HIT_MIN or 3)
     and (info.armour or 0) >= (goal._blitz_start_armour or 0)
     and not state.is_pill_suicider
end

-- Effective loiter-wait cap. Starts at ANGER_WAIT_MAX and shrinks (divisors
-- stack) when sitting out the pill's anger cooldown is cheap or pointless:
--   * pill one hit from death — a single shot kills it even fully angry, so the
--     whole wait is wasted (÷ANGER_WAIT_NEAR_KILL_DIV)
--   * our armour is high — we can tank the angry pill on approach, so the wait
--     matters far less (÷ANGER_WAIT_HIGH_ARMOUR_DIV)
local function effective_anger_wait_max(pill, info)
  local w = C.ANGER_WAIT_MAX
  if pill and (pill.health or 99) <= (C.ANGER_WAIT_NEAR_KILL_HP or 1) then
    w = w - (C.ANGER_WAIT_NEAR_KILL_SUB or 0)
  end
  if (info.armour or 0) >= (C.ANGER_WAIT_HIGH_ARMOUR_ARM or 9999) then
    w = w - (C.ANGER_WAIT_HIGH_ARMOUR_SUB or 0)
  end
  if w < 0 then w = 0 end
  return w
end

-- FINISH RUN (C.FINISH_RUN, 2026-10-15, Andrew: "if the pillbox is <= 4
-- health ... path to the pill itself and then as soon as there's a clear line
-- of fire, shoot").  A MODE, goal._finish_run, that rides the kill_hardline
-- substate (the same way the ping suicide run does): no plan_position, no
-- standoff, no approach spot, no shield.  steering.lua's kill_hardline block
-- drives the path to a square beside the pill at top speed, shoots any wall
-- that is the next square of that path (the path finder's wall-shoot edges),
-- and the moment shot_path_clear says the shell line to the pill is clear and
-- the pill is in shell reach it turns to the pill and fires, still driving in.
--
-- Enters when the take is a FORCED scenario attack order (M.order_forced:
-- Pillbox Tag's hunters on the built prize) and the pill's known armour is
-- 1..C.FINISH_RUN_MAX_ARMOUR.  Ends (FINISH_RUN_EXIT) when the pill dies (the
-- goal goes; capture follows in the normal flow), its armour climbs over the
-- cap, the forced order ends, or the knob goes off; for all but a dead pill
-- the take goes back to plan_position.  The armour exit cannot flap: a pill
-- never heals by itself, and a repair adds 4 a tree (PILL_REPAIR_AMOUNT), so a
-- repaired pill jumps well over the cap and stays out until it is shot back
-- down.  Pillbox Tag holds its prize at 3 (BUILT_ARMOUR), so there this exit
-- never fires.  No square beside the pill reachable: the take goes back to
-- plan_position and the run may start again FINISH_RUN_RETRY_TICKS later
-- (keel 0: the bad-square memory is wiped and the run tries again on the
-- next think).  Either way the bot never sits in an abort.  Returns true
-- when the caller must return.
function M.finish_run_update(goal, state, world, info, now)
  local pill = goal.target_id and world.pills[goal.target_id]
  local hp = pill and pill.health or 0
  local cap = C.FINISH_RUN_MAX_ARMOUR or 4
  if goal._finish_run then
    local why
    if not pill or hp <= 0 or pill.in_tank or pill.owner == "friendly" then
      why = "pill_dead"
    elseif not C.FINISH_RUN then why = "knob_off"
    elseif hp > cap then why = "armour_up"
    elseif not M.order_forced(state, goal) then why = "order_over"
    end
    if why then
      print2(string.format("FINISH_RUN_EXIT t=%d pill=#%s hp=%d reason=%s fired=%d",
        now, tostring(goal.target_id), hp, why, goal._fr_fired or 0))
      goal._finish_run = nil
      goal._kill_rush, goal._kill_rush_decided = nil, nil
      goal._hardline_abort, goal._hardline_bad = nil, nil
      goal._hardline_mx, goal._hardline_my = nil, nil
      if why == "pill_dead" then
        clear_attack_goal(state, "finish run: pill dead")
      else
        goal._plan_position_cleared = nil
        reset_to_plan_position(state, goal)
      end
      return true
    end
    goal.substate = "kill_hardline"
    goal._order_forced = true
    local wait = C.FINISH_RUN_RETRY_TICKS or 0
    if goal._hardline_abort and wait > 0 then
      -- No square beside the pill: the old way for a while, then try again.
      print2(string.format("FINISH_RUN_EXIT t=%d pill=#%s hp=%d reason=no_square why=%s retry_in=%d fired=%d",
        now, tostring(goal.target_id), hp, tostring(goal._hardline_abort), wait,
        goal._fr_fired or 0))
      goal._fr_retry_at = now + wait
      goal._finish_run = nil
      goal._kill_rush, goal._kill_rush_decided = nil, nil
      goal._hardline_abort, goal._hardline_bad = nil, nil
      goal._hardline_mx, goal._hardline_my = nil, nil
      goal._plan_position_cleared = nil
      reset_to_plan_position(state, goal)
      return true
    end
    if goal._hardline_abort then
      print2(string.format("FINISH_RUN_RETRY t=%d pill=#%s why=%s",
        now, tostring(goal.target_id), tostring(goal._hardline_abort)))
      goal._hardline_bad, goal._hardline_abort = nil, nil
      goal._hardline_mx, goal._hardline_my = nil, nil
    end
    return true
  end
  if not C.FINISH_RUN or goal._ping_suicide then return false end
  if not pill or hp <= 0 or hp > cap or pill.in_tank or pill.owner == "friendly" then
    return false
  end
  if not M.order_forced(state, goal) then return false end
  if goal._fr_retry_at and now < goal._fr_retry_at then return false end
  print2(string.format("FINISH_RUN_ENTER t=%d pill=#%s@(%d,%d) hp=%d cap=%d from=%s reason=forced_order_low_armour",
    now, tostring(goal.target_id), goal.mx or -1, goal.my or -1, hp, cap,
    tostring(goal.substate)))
  goal._finish_run = true
  goal._order_forced = true
  goal.substate = "kill_hardline"
  goal._kill_rush, goal._kill_rush_decided = true, true
  goal._hardline_abort, goal._hardline_bad = nil, nil
  goal._hardline_mx, goal._hardline_my = nil, nil
  goal._aim_locked = nil
  goal.wall_shield, goal.wall_mx, goal.wall_my = false, nil, nil
  return true
end

local function update_attack_substate_body(goal, state, world, info)
  if goal.kind ~= "attack_pill" then return end

  -- True multi-tank blitz? (commander + >= 1 committed soldier, or we're a
  -- soldier joining one.) Lets the take skip solo-only caution below.
  local blitz_2plus = goal._blitz and blitz_tank_count(goal, state, info) >= 2 or false
  -- PT2_STANDOFF_FIRST_BLOCKER / PT2_TIE_TANK_ANGLE (Andrew 2026-12-08: "I
  -- had actually meant ONLY for blitz"): pt2_attack.build_inp reads this
  -- mark; with it unset the take's v2 run is the same as with both knobs off.
  goal._pt2_blitz2 = blitz_2plus or nil

  -- Blitz "in position / aimed" status is a CURRENT-TICK fact, true only while
  -- actually sitting in blitz_wait (in position, facing the pill). Default-clear
  -- it every tick here; the blitz_wait handler (and the in-position transitions)
  -- re-set it below. Without this it was sticky — a soldier that reached
  -- blitz_wait then dropped back to approach kept broadcasting rdy=1, and the
  -- commander GO'd without actually waiting for it.
  state.squad_blitz_in_position = nil
  state.squad_blitz_aimed       = nil

  -- A human drawing this pill's fire walked onto our spot: plan a fresh one.
  -- 2026-10-14 (Andrew, PR #510 review item 3): or, with no flag on this
  -- pill, a human ally stopped on or next to our spot (ally_spot_repick).
  do
    local f = state._human_decoy
    if f and f.tid == goal.target_id then human_decoy_repick(state, goal, world, info)
    else ally_spot_repick(state, goal, info) end
  end

  state._attack_substate_name = goal.substate
  -- Tally on-target shots and bump bullets_needed for any misses.
  update_shot_accounting(goal, world, state.tick)

  -- HUD: kill attempt indicator (top-left)
  if BRAIN_DEBUG_MODE and goal._kill_attempt ~= nil and viz.is_on("hud_kill_attempt") then
    local label = goal._kill_attempt and "KILL ATTEMPT" or "DAMAGE ONLY"
    local r, g, b = goal._kill_attempt and 100 or 255,
                    goal._kill_attempt and 255 or 200,
                    goal._kill_attempt and 100 or 50
    viz.hud_text("hud_kill_attempt", 10, 160, label, "topleft", r, g, b, 255)
    local _viz_pill_hp = goal.target_id and (function()
      local p = world.pills[goal.target_id]
      return p and p.health or 0
    end)() or 0
    local _viz_obstacle = (goal._bullets_needed or 0) - _viz_pill_hp
    if _viz_obstacle < 0 then _viz_obstacle = 0 end
    viz.hud_text("hud_kill_attempt", 10, 175,
      string.format("needed=%d (hp=%d + obstacles=%d)",
                    goal._bullets_needed or 0, _viz_pill_hp, _viz_obstacle),
      "topleft", 200, 200, 200, 255)
    viz.hud_text("hud_kill_attempt", 10, 190,
      string.format("fired=%d on_pill=%d misses=%d",
                    goal._fired or 0,
                    goal._on_target_fired or 0,
                    goal._on_target_misses or 0),
      "topleft", 0, 255, 255, 255)
  end

  -- Floating count above the target pill:
  --   "<on-target shots still in flight> / <pill HP remaining>"
  -- A tree-blocked shot drops out of the in-flight side without changing
  -- the HP side, so the indicator visibly goes down by one rather than
  -- pretending we somehow need more bullets to kill the pill.
  if BRAIN_DEBUG_MODE and goal._fired and goal._fired > 0 and viz.is_on("pill_shot_count") then
    local pill_hp = 0
    if goal.target_id then
      local p = world.pills[goal.target_id]
      pill_hp = p and p.health or 0
    end
    -- Cyan = the pill's remaining HP (one number). Orange (tank_shots_hit_pill)
    -- = shells in the air that will hit. When orange >= cyan the kill is locked.
    viz.text("pill_shot_count", goal.mx + 0.5, goal.my - 0.6,
      string.format("%d", pill_hp),
      "center", 0, 255, 255, 255)
  end

  -- Orange counter — shells currently IN THE AIR that will HIT this pill: an
  -- on-target in-flight shot is one whose C-sim trajectory (cpf.simulate_shot,
  -- run each tick by update_shot_accounting) reaches the pill tile with NO
  -- forest/wall/other-pill blocking first. That's exactly goal._on_target_in_flight.
  -- Own layer so it toggles independently of the cyan pill_shot_count.
  if BRAIN_DEBUG_MODE and viz.is_on("tank_shots_hit_pill") and (goal._on_target_in_flight or 0) > 0 then
    viz.text("tank_shots_hit_pill", goal.mx + 0.5, goal.my - 1.1,
      string.format("air %d", goal._on_target_in_flight),
      "center", 255, 165, 0, 255)
  end

  local tmx = bit.rshift(info.tankx, 8)
  local tmy = bit.rshift(info.tanky, 8)
  local now = state.tick
  local pmx, pmy = goal.mx, goal.my

  if not goal.substate then goal.substate = "plan_position" end
  -- Person's attack order: has the blitz-wait cap run out? (M.human_blitz_cap_over)
  goal._hcap_over = M.human_blitz_cap_over(goal, state, now or 0)

  -- Kill-claim blitz size (KILL_PICKUP_PAIR_MIN_SQUAD): keep the largest party
  -- seen on this take, so mark_kill_pickup still has it if members drop off
  -- the take (or their broadcasts go stale) right before the pill dies.
  if (C.KILL_PICKUP_PAIR_MIN_SQUAD or 0) > 0 and (goal._blitz or goal._blitz_committed) then
    local n
    if goal._blitz_party_tick == now and goal._blitz_party then
      n = goal._blitz_party
    else
      n = blitz_party_count(state, now, info.player_number or -1, goal.target_id)
    end
    if n > (goal._kp_party_max or 1) then goal._kp_party_max = n end
  end

  -- PING SUICIDE RUN (orders.lua). The goal rides kill_hardline, the straight
  -- rush: path to a tile beside the pill with the pill's own danger taken off
  -- the costs, fire whenever aligned. None of the blitz, LGM-near or
  -- plan_position hold code below runs. The run ends only on pill death
  -- (here) or tank death (orders.on_death). When no tile beside the pill is
  -- reachable, kill_hardline sets _hardline_abort; wipe the bad-tile memory
  -- every PING_SUICIDE_RETRY_TICKS and try again instead of giving up.
  if goal._ping_suicide then
    goal.substate = "kill_hardline"
    local pill = world.pills[goal.target_id]
    if not pill or (pill.health or 0) <= 0 or pill.in_tank
       or pill.owner == "friendly" then
      clear_attack_goal(state, "suicide run: pill dead")
      return
    end
    if goal._hardline_abort
       and now - (goal._suicide_wipe or -1e9) >= (C.PING_SUICIDE_RETRY_TICKS or 50) then
      goal._suicide_wipe = now
      goal._hardline_bad, goal._hardline_abort = nil, nil
      goal._hardline_mx, goal._hardline_my = nil, nil
    end
    return
  end

  -- FINISH RUN (C.FINISH_RUN; M.finish_run_update above).
  if M.finish_run_update(goal, state, world, info, now) then return end

  -- WEAK PILL STRAIGHT (C.WEAK_PILL_STRAIGHT; weak_pill.lua).
  do
    local r = require("weak_pill").update(goal, state, world, info, now,
      squad.blitz_only(state) and not goal._blitz_committed)
    if r == "start" then return
    elseif r == "swerve" then
      enter_swerve(goal, world, state, info, pmx, pmy, "defensive")
      return
    elseif r == "dead" then
      clear_attack_goal(state, "weak pill straight: pill dead")
      return
    elseif r == "replan" then
      goal._plan_position_cleared = nil
      reset_to_plan_position(state, goal)
      return
    end
  end

  -- ATTACK PING = "CHARGE NOW" (C.PING_ATTACK_CHARGE_NOW; orders.lua keeps
  -- state._charge_now).  Decided once per goal, on the first think that sees
  -- the record:
  --   * no blocker standing in this take's wall slots (goal._wall_build_list:
  --     a slot that is a building, half-built wall or pillbox, built this take
  --     or already there): in to shell range, firing -- kill_hardline, which
  --     aims at the pill with the suicide-run aim and paces like the suicide
  --     run (steering.lua: SUICIDE_AIM_AT_PILL, SUICIDE_PACE_AHEAD_TILES,
  --     SUICIDE_HOLD_MARGIN_TILES) but is NOT a suicide run (CHARGE_NOW_IGNORE_SAFETY waives armour, flee,
  --     refuel and shell aborts; see constants.lua): the other goal rules still
  --     apply.  A blitz commander also sends GO so its soldiers go in too.
  --   * a blocker standing: the careful way with no waits and no more
  --     blockers (the hooks test goal._charge_now and are marked CHARGE NOW
  --     below: gather_trees, the approach build decision, blitz_wait,
  --     build_walls and the aim anger gate).
  -- When the straight rush finds no tile beside the pill (kill_hardline's
  -- _hardline_abort) the goal is NOT dropped: it falls back to the careful
  -- way (goal._charge_now_careful, which also keeps the 1-HP kill_hardline
  -- shortcuts off so it does not go back into the same dead end).
  -- FORCED SCENARIO ORDER (C.ORDER_HINT_FORCE): read afresh every think, so
  -- it ends the moment the order does.
  goal._order_forced = M.order_forced(state, goal) or nil
  goal._order_person = M.order_waives_floor(state, goal) or nil
  do
    local cn = state._charge_now
    if cn and cn.tid == goal.target_id and not goal._charge_now then
      goal._charge_now = true
      local placed = false
      for _, wp in ipairs(goal._wall_build_list or {}) do
        local tt = U.ttype(wp.mx, wp.my)
        -- A friendly pill worth a wall or more is a blocker too (the terrain
        -- map does not show pills).
        if tt == C.T_BUILDING or tt == C.T_HALFBUILD or tt == C.T_PILLBOX
           or require("pill_cover").square_walls(world, wp.mx, wp.my) > 0 then
          placed = true; break
        end
      end
      -- The straight rush already found no tile beside this pill a moment
      -- ago (the kill_hardline abort below set state._charge_now_abort) and
      -- the goal dropped and came back as a new table: go the careful way
      -- at once, or the bot loops rush -> abort -> careful -> drop.
      local ab = state._charge_now_abort
      if not placed and ab and ab.tid == goal.target_id
         and now - (ab.t or 0) < (C.CHARGE_NOW_ABORT_WAIVE_TICKS or 500) then
        placed = true
        goal._charge_now_careful = true
      end
      print2(string.format("CHARGE_NOW t=%d pill=#%s sub=%s blocker=%s -> %s",
        now, tostring(goal.target_id), tostring(goal.substate), tostring(placed),
        placed and "careful (no waits, no more blockers)" or "kill_hardline"))
      if not placed then
        if goal._blitz and state.squad_role == "c" then
          goal._blitz_go = true        -- init.lua broadcasts bgo from this
          state.squad_blitz_go = true
        end
        goal.substate = "kill_hardline"
        goal._kill_rush = true
        goal._kill_rush_decided = true
        goal._hardline_abort, goal._hardline_bad = nil, nil
        goal._hardline_mx, goal._hardline_my = nil, nil
        goal._aim_locked = nil
        goal.wall_shield, goal.wall_mx, goal.wall_my = false, nil, nil
        return
      end
    end
  end

  -- CONTESTED TAKE, re-checked. The GO-time check only sees the enemies that
  -- were near the pill at GO; a defender that rolls up mid-charge should flip
  -- the party just the same. Commander only, only once GO has actually gone out
  -- (goal._blitz_go, the flag every GO route sets, or goal._blitz_su_done, set
  -- by the two GO sites that designate) and only on the bot's REPLAN ticks:
  -- init.lua stamps state.replan_this_tick above this call, and a replan is
  -- already the cadence at which this bot re-reads the world. Cheap either way
  -- (a scan of this tick's visible hostile tanks). The latch is the goal's
  -- contested MODE: once a party of 2+ has been designated ("done") this stops
  -- entirely, so a take designates at most once. A "solo" check sets no mode,
  -- so a take that later gains a soldier is still caught here.
  -- BOTH flags are on the GOAL, never state.squad_blitz_go: that one is only
  -- cleared on death/reset_blitz_state, so a commander that finished one take
  -- and opened another in the same life still carries it, and this check would
  -- fire on the new take BEFORE its GO.
  if state.squad_role == "c" and goal._blitz and state.replan_this_tick
     and (goal._blitz_go or goal._blitz_su_done)
     and not goal._blitz_contested_mode then
    blitz_contested_check(goal, state, world, info, now)
  end

  -- Squad blitz: a soldier attacking its commander's blitz pill flags the goal
  -- and, once committed, heads straight to its NEGOTIATED engage spot via the
  -- normal `approach`. If the blitz ends — commander died (squad_cmdr cleared)
  -- or the squad retargeted — drop the take entirely.
  -- Committed takes are NOT aborted by the blitz ending — once we've started
  -- EXECUTING (building the shield, aiming, charging, firing) we finish the
  -- kill. Only bail from a PRE-COMMIT substate (plan_position / approach /
  -- blitz_wait). NOTE: _blitz_committed is only latched by the blitz_wait GO
  -- handshake, but a full-pill commander blitz fires via the normal PPT path
  -- (build_walls→aim→charge→…→shoot_pill) and never sets it — so the substate
  -- gate, not _blitz_committed alone, is what protects a live shoot_pill from
  -- the abort (saw it clobber one: 20260604_141133 bot0 t4911).
  local _blitz_precommit = goal.substate == "plan_position"
                           or goal.substate == "approach"
                           or goal.substate == "blitz_wait"
  -- ...but NOT for the blitz COMMANDER. squad_blitz_target is recomputed from
  -- scratch every tick in squad.update and is only re-set for a bot whose role
  -- reads COMMANDER that tick; the DYNAMIC_COMMANDERS partition flickers, so a
  -- bot LEADING its own blitz briefly loses squad_blitz_target on an off-tick
  -- even though it's still on the same pill. goal._blitz_cmdr (latched below)
  -- marks "we're the commander of this take" so the flicker can't make us abort
  -- our own blitz with a bogus "commander gone" (saw bot8 do exactly this).
  -- "Blitz ended" = the commander really left (we're no longer committed to
  -- anyone — squad_blitz_accepted cleared) OR the squad genuinely retargeted to a
  -- DIFFERENT non-nil pill. A nil squad_blitz_target while STILL committed is a
  -- transient bookkeeping gap (the commander's /info state target went stale while
  -- it only sent bac/pblk), NOT the commander leaving — don't drop our negotiated
  -- standoff over it (saw bot0 lose its approach spot exactly this way).
  -- C.BLITZ_NO_DOUBLE_TAKE (2026-11-22): a take under a double-take plan
  -- (pt2_dbl.no_blitz: the take's own v2 plan kills 2+ pills, or our
  -- double-take cache qualifies on the pill) is never a blitz. Other tanks
  -- at the pill pull its fire off the set directions the plan needs. Before
  -- GO we drop the blitz and finish solo with the plan's walls and pills
  -- (_blitz_solo: the existing solo-take latch). squad.update then opens no
  -- call and says "dbl", so committed soldiers leave. A committed soldier
  -- (squad_blitz_accepted) runs the commander's plan, not its own: no check.
  if C.BLITZ_NO_DOUBLE_TAKE and not state.squad_blitz_accepted
     and not goal._blitz_committed and not goal._blitz_solo
     and require("pt2_dbl").no_blitz(state, goal, world, info, now) then
    local _was = goal._blitz
    goal._blitz      = false
    goal._blitz_solo = true
    if goal.substate == "blitz_wait" then
      -- the degrade-to-solo path below does the same: re-approach so the
      -- in-position decision builds the shield for a solo take
      goal.substate = "approach"
      goal._blitz_ready_since = nil
      state.squad_blitz_in_position = nil
    end
    print2(string.format("BLITZ_DBL_SOLO t=%d pill=#%s why=%s was_blitz=%s sub=%s -- double take, no blitz",
      now, tostring(goal.target_id), tostring(goal._blitz_dbl), tostring(_was), tostring(goal.substate)))
  end
  local _cmdr_gone  = not state.squad_blitz_accepted
  local _retargeted = state.squad_blitz_target and goal.target_id ~= state.squad_blitz_target
  if goal._blitz and not goal._blitz_committed and _blitz_precommit
     and not goal._blitz_cmdr
     and (_cmdr_gone or _retargeted) then
    state.squad_blitz_engage_mx, state.squad_blitz_engage_my = nil, nil
    state.squad_blitz_engage_fx, state.squad_blitz_engage_fy = nil, nil
    state.squad_blitz_engage_deg = nil
    state.squad_blitz_in_position = nil
    clear_attack_goal(state, "blitz ended: commander gone / squad retargeted")
    return
  end
  -- C.BLITZ_CANCEL_CLEARS_ACCEPT (bug found in blitz_safety_S2 Dec 8 2026):
  -- a committed soldier still planning or driving to its spot runs the same
  -- "commander on this take" test as blitz_wait, so a commander that went
  -- to another goal or pill drops us now, not at blitz_wait. An open bco
  -- call on our pill (blitz_calls, cleared by bcc) also counts as "on the
  -- take": the commander's /info state goal can be stale. So does a fresh
  -- bac that names us (M.blitz_cmdr_accepts_us, as squad.update reads it).
  if C.BLITZ_CANCEL_CLEARS_ACCEPT and goal._blitz and not goal._blitz_committed
     and not goal._blitz_cmdr and state.squad_blitz_accepted
     and (goal.substate == "plan_position" or goal.substate == "approach")
     and not M.blitz_cmdr_on_take(state, goal.target_id)
     and not M.blitz_cmdr_accepts_us(state, goal.target_id,
                                     info and info.player_number, now) then
    local _call = state.blitz_calls and state.squad_cmdr
                  and state.blitz_calls[state.squad_cmdr]
    if not (_call and _call.pill == goal.target_id) then
      print2(string.format("BLITZ_CMDR_OFF_TAKE t=%d C%s pill=#%s sub=%s -- commander not on this take, drop",
        now, tostring(state.squad_cmdr), tostring(goal.target_id), tostring(goal.substate)))
      state.squad_blitz_engage_mx, state.squad_blitz_engage_my = nil, nil
      state.squad_blitz_engage_fx, state.squad_blitz_engage_fy = nil, nil
      state.squad_blitz_engage_deg = nil
      state.squad_blitz_in_position = nil
      clear_attack_goal(state, "blitz ended: commander not on this take")
      return
    end
  end
  -- _blitz_solo latches when a blitz falls back to a solo protected take (nobody
  -- joined by the time we were in position) so the blitz transition can't grab
  -- us again — we finish the take solo with the normal blocker/wall-shield plan.
  if M.blitz_adopt_ready(state, goal.target_id, goal._blitz_solo) then
    goal._blitz = true
    -- C.BLITZ_COUNT_ON_COMMIT: blitz_2plus was read at the top of this think,
    -- before the line above, so count the tanks again.
    if C.BLITZ_COUNT_ON_COMMIT then
      blitz_2plus = blitz_tank_count(goal, state, info) >= 2
      goal._pt2_blitz2 = blitz_2plus or nil
    end
    -- Latch commander-ness for this take. Reaching here with NO squad_cmdr can
    -- only mean we're the COMMANDER: a soldier's squad_blitz_target is always
    -- set alongside squad_cmdr (the accept/commit path), whereas a commander's
    -- comes from the role==COMMANDER branch in squad.update with squad_cmdr nil.
    -- Latch-only (never cleared here) so a later role flicker can't unset it
    -- mid-take; it dies with the goal via clear_attack_goal.
    if not state.squad_cmdr then goal._blitz_cmdr = true end
    -- The blitz goal is only adopted once the negotiation is ACCEPTED (squad
    -- layer), so reaching here means we're committed. The blitz CALL is an
    -- ongoing PARALLEL thing — goal._blitz drives bco recruiting + the bes
    -- standoff broadcast every tick, active for the whole approach — NOT a
    -- blocking substate.
    --   * Soldier (squad_cmdr set): commit the NEGOTIATED engage spot and head
    --     to its setup point via the normal `approach`. No re-scan.
    --   * Commander (no squad_cmdr): stay in plan_position and plan the take as
    --     a normal PPT (standoff + wall-shield). At the in-position decision it
    --     SKIPS the walls if squadmates joined (a double-take overwhelms with no
    --     walls), else builds them for a solo protected take.
    if state.squad_cmdr then
      -- Just DEFERRED from commander to soldier (role flipped c->s, e.g. yielding
      -- to a lower-pn ally also opening on this pill)? goal._blitz_cmdr is latched
      -- ONLY while we led this take as commander (set when squad_cmdr was nil), so
      -- its presence now — with squad_cmdr set — means the goal still carries the
      -- commander's OWN plan: a self-picked standoff + setup point, a latched
      -- _blitz_started, and possibly a commander-only BUILD substate (gather_trees
      -- / build_walls / detree / ws_*). Left alone we'd FREEZE in a build substate
      -- OR drive to the OLD self-picked setup point — the soldier commit below is
      -- gated on `not _blitz_started`, so it never overrides, and we only re-commit
      -- much later when we happen to re-enter a build substate (saw a deferred bot
      -- run its whole commander plan ~450 ticks before correcting). Shed ALL
      -- commander planning AND the stale standoff/nav target so the soldier
      -- re-commits to the NEGOTIATED engage spot from plan_position. Clearing
      -- _blitz_cmdr makes this fire exactly once (the commit below latches
      -- _blitz_started fresh; squad_blitz_engage_mx — the negotiated spot — is left
      -- untouched). NOTE: do NOT clear state.squad_blitz_engage_mx here — that's the
      -- negotiated soldier standoff blitz_commit_negotiated reads next.
      if goal._blitz_cmdr then
        print2(string.format("BLITZ_SOLDIER_RESET t=%d pill=#%s cmdr-sub=%s -> plan_position (deferred c->s, drop stale standoff/setup)",
          now, tostring(goal.target_id), tostring(goal.substate)))
        goal.substate         = "plan_position"
        goal._blitz_started   = nil
        goal._blitz_cmdr      = nil
        goal._wall_build_list = nil
        goal.standoff_fx, goal.standoff_fy = nil, nil
        goal.standoff_mx, goal.standoff_my = nil, nil
        goal.approach_fx, goal.approach_fy = nil, nil
        goal.approach_mx, goal.approach_my = nil, nil
        goal._approach_start  = nil
      end
      -- SOLDIER: commit the NEGOTIATED, de-conflicted engage spot as our
      -- standoff. Allow this from plan_position OR approach: with discount-driven
      -- joining the soldier is already on the blitz pill's attack_pill while it
      -- negotiates, so its OWN plan_position scan can run and advance the goal to
      -- approach (picking a spot that clashes with the commander, since both use
      -- the same scorer) BEFORE the squad layer marks it committed. Re-committing
      -- here overrides that self-scan with the negotiated spot once committed.
      local in_precommit = M.blitz_soldier_precommit_sub(goal.substate)
      if in_precommit and not goal._blitz_started then
        goal._blitz_started = true
        -- C.BLITZ_SOLDIER_SKIP_SOLO_BUILD: leaving our own solo build
        -- substate for the blitz; drop its per-substate timers and list.
        if goal.substate ~= "plan_position" and goal.substate ~= "approach" then
          print2(string.format("BLITZ_SOLDIER_SKIP_SOLO_BUILD t=%d pill=#%s sub=%s -> blitz commit",
            now, tostring(goal.target_id), tostring(goal.substate)))
          goal._trees_for_walls      = nil
          goal._gather_start         = nil
          goal._gather_last_progress = nil
          goal._gather_last_trees    = nil
          goal._wall_build_list      = nil
        end
        if not blitz_commit_negotiated(goal, state, world, info, pmx, pmy) then
          -- No negotiated/derivable spot yet — retry the commit next tick.
          goal._blitz_started = nil
          print2(string.format("BLITZ_COMMIT t=%d NO-SPOT (retry) pill=#%s", now, tostring(goal.target_id)))
          -- C.BLITZ_NOSPOT_RENEGOTIATE: committed with no engage spot. Drop
          -- the accept so squad.update negotiates a fresh, arbiter-checked
          -- spot; the blitz-ended check then clears this goal next tick.
          if C.BLITZ_NOSPOT_RENEGOTIATE and state.squad_blitz_accepted then
            print2(string.format("BLITZ_ACCEPT_DROP t=%d C%s -- committed with no engage spot, renegotiate",
              now, tostring(state.squad_blitz_accepted)))
            state.squad_blitz_accepted = nil
            state._blitz_commit_tick   = nil
          end
        else
          print2(string.format("BLITZ_COMMIT t=%d pill=#%s standoff=(%d,%d) approach/SETUP=(%.1f,%.1f) sub->approach",
                now, tostring(goal.target_id), goal.standoff_mx or -1, goal.standoff_my or -1,
                goal.approach_fx or -1, goal.approach_fy or -1))
        end
      end
      blitz_sync_engage(state, goal, now)
      -- brj for a COMMITTED soldier: drop the rejected spot and replan
      -- (M.blitz_brj_replan). Anything but "none" ends this tick's update.
      if M.blitz_brj_replan(state, goal, pmx, pmy, now) ~= "none" then return end
    elseif goal.substate == "plan_position" and not goal._blitz_started then
      -- COMMANDER: plan its own take at plan_position (standoff + wall-shield).
      goal._blitz_started = true
      print2(string.format("BLITZ_COMMIT t=%d pill=#%s commander -> plans own take (plan_position)", now, tostring(goal.target_id)))
    end
  end

  -- C.BLITZ_SPOT_RECHECK (Andrew Dec 8 2026): test the blitz standoff on the
  -- way, before GO (M.blitz_spot_recheck).  "leave" cleared the take.
  if C.BLITZ_SPOT_RECHECK and M.blitz_spot_recheck(state, world, info, goal, now) == "leave" then
    return
  end
  -- C.BLITZ_COMMANDER_JOIN_BLOCKER (Andrew Dec 8 2026): the first soldier
  -- joined: the commander's blocker search at its standoff, once
  -- (M.blitz_cmdr_join_blocker).
  if C.BLITZ_COMMANDER_JOIN_BLOCKER then M.blitz_cmdr_join_blocker(state, world, info, goal, now) end

  -- BLITZ-ONLY GATE ("blitzonly" flag / C.BLITZ_ONLY_PILL_ATTACKS, see
  -- squad.blitz_only). A take may sit in the pre-GO substates (the ones a
  -- blitz call stays open in: plan_position / approach / gather_trees /
  -- detree / build_walls / blitz_wait) as long as it likes -- that is where a
  -- commander calls, recruits and gathers. It may go past them (aim, charge,
  -- in_range_*, shoot_pill, engage, swerve, kill_hardline, ...) ONLY as a
  -- committed blitz: goal._blitz, goal._blitz_committed (commit_fire latched it
  -- on a real GO -- quorum met, or the soldier heard GO) and not the solo
  -- fall-back _blitz_solo. Anything else is a solo attack and the take is
  -- dropped. The pool gate (goals.lua apply_blitz_only_gate) keeps most solo
  -- takes from being picked at all; this is the backstop for the ones that
  -- were picked (role changed, the call closed, a take that never became a
  -- blitz) so none of them fires on the pill.
  if squad.blitz_only(state) then
    local _bo_sub = goal.substate or "plan_position"
    if not squad.BLITZ_CALL_OPEN_SUB[_bo_sub]
       and not (goal._blitz and goal._blitz_committed and not goal._blitz_solo)
       -- CHARGE NOW: a person told this bot to go in; that is not a solo
       -- take the blitz-only rule should drop.
       and not goal._charge_now then
      print2(string.format("BLITZ_ONLY_ABORT t=%d pill=#%s sub=%s blitz=%s committed=%s solo=%s role=%s [%s] -- would attack the pill outside a committed blitz", now, tostring(goal.target_id), _bo_sub, tostring(goal._blitz), tostring(goal._blitz_committed), tostring(goal._blitz_solo), tostring(state.squad_role), squad.blitz_only_label(state)))
      clear_attack_goal(state, "blitz_only: " .. _bo_sub .. " outside a committed blitz")
      return
    end
  end

  -- LGM-near-pill abort: a hostile LGM within the danger radius of the
  -- target pill means the defender is right there ready to retake /
  -- repair, AND will be supported by their tank. Different reaction
  -- depending on substate:
  --   * "Firing" substates (charge / shoot_pill / engage / in_range_aim
  --     [_finetune]) — we have rounds in flight or are about to fire;
  --     enter swerve to dodge return-fire instead of bailing flat-footed.
  --   * Everything else — clear_attack_goal so pick_goal picks something
  --     safer next tick.
  -- Either way, stamp pill_danger_nearby[pill_id] = now + ~30s so the
  -- eval re-pick adds a danger_nearby ×1.5 multiplier and we don't
  -- bounce right back onto this same pill.
  if goal.substate ~= "kill_hardline" then
    local LGM_RADIUS = C.PILL_DANGER_NEARBY_RADIUS or 3
    local lgm_seen = nil
    local perc = state.perc
    if perc and perc.enemy_lgms then
      for _, el in ipairs(perc.enemy_lgms) do
        local dx = (el.mx or 0) - pmx
        local dy = (el.my or 0) - pmy
        if dx >= -LGM_RADIUS and dx <= LGM_RADIUS
           and dy >= -LGM_RADIUS and dy <= LGM_RADIUS then
          lgm_seen = el
          break
        end
      end
    end
    if lgm_seen then
      local pid = goal.target_id
      if pid then
        state.pill_danger_nearby = state.pill_danger_nearby or {}
        state.pill_danger_nearby[pid] = now + (C.PILL_DANGER_NEARBY_TICKS or 1500)
      end
      local FIRING_SUBS = {
        charge=true, shoot_pill=true, engage=true,
        in_range_aim=true, in_range_aim_finetune=true,
      }
      local cur_sub = goal.substate or "?"
      -- Committed blitz: the squad converges together and commits to the kill.
      -- Don't break off defensively just because a defender LGM is near — only
      -- swerve once we've actually TAKEN damage (armour dropped below the value
      -- we committed with). Until then, hold the line and keep firing.
      local blitz_hold = goal._blitz_committed
                         and (info.armour or 0) >= (goal._blitz_start_armour or 0)
      -- Pill-suicider: never peels off a take it is already firing on, so a
      -- defender LGM arriving is not a reason to swerve OR abort — it holds
      -- exactly like a committed blitz and keeps shooting. (Same fall-through
      -- branch, so nothing else in this block changes.)
      if not blitz_hold and state.is_pill_suicider and FIRING_SUBS[cur_sub] then
        blitz_hold = true
        if BRAIN_DEBUG_MODE then print2(string.format("SWERVE_SKIP t=%d site=lgm_near reason=pill_suicider sub=%s", state.tick or 0, cur_sub)) end
      end
      -- A FORCED scenario order (M.order_forced) holds the same way, in any
      -- substate: the bot goes on to its firing spot and shoots, rather than
      -- dropping the take for the order to pick it again next think.
      if not blitz_hold and goal._order_forced then
        blitz_hold = true
        if goal._forced_hold_sub ~= cur_sub then
          goal._forced_hold_sub = cur_sub
          print2(string.format("FORCED_HOLD t=%d site=lgm_near pill=#%s sub=%s lgm@(%d,%d)",
            now, tostring(goal.target_id), cur_sub, lgm_seen.mx or -1, lgm_seen.my or -1))
        end
      end
      -- C.ALLY_READY_HOLD_LGM: an ally is on this pill with us; stay.
      if not blitz_hold and require("ally_ready").hold_lgm(state, goal, now, lgm_seen.mx, lgm_seen.my) then
        blitz_hold = true
      end
      if FIRING_SUBS[cur_sub] and not blitz_hold then
        print(string.format(TAG ..
          " ATTACK: LGM@(%d,%d) within %dt of pill@(%d,%d) — entering swerve from %s",
          lgm_seen.mx or -1, lgm_seen.my or -1, LGM_RADIUS, pmx, pmy, cur_sub))
        enter_swerve(goal, world, state, info, pmx, pmy, "defensive")
        return
      elseif blitz_hold then
        -- Hold: keep firing through the danger. Fall through to the substate
        -- handler below instead of swerving or aborting.
      else
        clear_attack_goal(state, string.format(
          "abort@%s — enemy LGM@(%d,%d) within %dt of pill@(%d,%d)",
          cur_sub, lgm_seen.mx or -1, lgm_seen.my or -1, LGM_RADIUS, pmx, pmy))
        return
      end
    end
  end

  -- Before committing to plan_position, wait for the LGM to return.
  -- Without the builder we can't capture after killing or build shields.
  -- If the LGM is out (not in tank, not dead) and the builder isn't
  -- actively dispatching it for THIS goal's purposes (gather_trees etc.),
  -- hold in plan_position without doing work — the LGM will return and
  -- we resume. This avoids aborting the goal (which causes oscillation)
  -- while still not starting the expensive angle sweep until the LGM
  -- is available.
  -- kill_hardline doesn't need the builder (no post-kill capture/shield), so
  -- a hardline candidate must NOT be held here — let it fall through to the
  -- plan_position detection below and switch immediately.
  local _hardline_candidate = goal.substate == "plan_position"
    and pill and (pill.health or 0) == 1
    and info.armour >= (C.ATTACK_RUSH_MIN_ARMOUR or 5)
    and ((pill.anger or 0) <= (C.ATTACK_RUSH_MAX_ANGER or 0.34)
         -- ...or known-calm by time: a 1-HP pill can't re-heat, so once it's
         -- gone PILL_ANGER_DECAY ticks without a hit it's fully calm even if
         -- the anger proxy reads stale-high.
         or ((state.tick or 0) - (pill.last_hit_tick or 0)) >= (C.PILL_ANGER_DECAY or 3000))
  -- ...and a man the brain has already flagged state.lgm_stranded is NOT
  -- coming back, so waiting for him is not a wait, it is a freeze. On
  -- Everard (2026-09-07) this hold ran for 79k ticks: the tank never moved,
  -- so the static danger field over its tile never cleared, so the
  -- rescue_lgm override that would have fetched the man stayed suppressed,
  -- so the man never returned. Skipping the hold on a stranded man breaks
  -- that loop from this side; goals.lua's RESCUE_LGM_SUPPRESS_BY_FIRE_AGE
  -- breaks it from the other. Deliberately no timeout: a man who is merely
  -- walking home is still worth waiting for, and every freeze seen so far
  -- had the stranded flag set.
  local _pp_hold_stranded = C.ATTACK_PP_HOLD_SKIP_STRANDED
                            and state.lgm_stranded or false
  -- C.BLITZ_BLOCKER_PILL (waste fix 2026-12-08, arena A take 1): a blitz
  -- member whose man is out on its blocker job does not wait for him; the
  -- tank goes and he walks back to it (blitz_blocker.man_on_job). The hold
  -- held the tank ~490 ticks after a BRJ replan.
  local _pp_hold_bbk = C.BLITZ_BLOCKER_PILL and goal._blitz
                       and goal.substate == "plan_position"
                       and require("blitz_blocker").man_on_job(goal, info, state.tick or 0)
  if _pp_hold_bbk and BRAIN_DEBUG_MODE and not goal._pp_hold_bbk_logged then
    goal._pp_hold_bbk_logged = true
    print2(string.format("PP_HOLD_LGM t=%d pill=(%d,%d) skip why=bbk_man_out man_status=%d",
      state.tick or 0, pmx, pmy, info.man_status or -1))
  end
  if goal.substate == "plan_position"
     and not goal.scan_spots
     and not _hardline_candidate
     and not _pp_hold_stranded
     and not _pp_hold_bbk
     -- A person's attack order past HUMAN_ATTACK_BLITZ_WAIT_MAX_S does not
     -- wait for the man: the tank goes and he walks back to it.
     and not goal._hcap_over
     and info.man_status ~= C.LGM_INTANK
     and info.man_status ~= C.LGM_DEAD then
    if BRAIN_DEBUG_MODE then
      -- A silent hold is the whole bug; print it once every 50 ticks so a
      -- BrainTest session shows the wait instead of just showing nothing.
      local _now = state.tick or 0
      if not goal._pp_hold_since then goal._pp_hold_since = _now end
      if not goal._pp_hold_print
         or (_now - goal._pp_hold_print) >= 50 then
        goal._pp_hold_print = _now
        print2(string.format(
          "PP_HOLD_LGM t=%d pill=(%d,%d) man_status=%d stranded=%s held=%d",
          _now, pmx, pmy, info.man_status or -1,
          tostring(state.lgm_stranded or false),
          _now - goal._pp_hold_since))
      end
    end
    -- C.ATTACK_PP_HOLD_ASHORE: a tank with no boat never waits on a river
    -- square. The man cannot step onto river to reach it, and in water
    -- init.lua runs no goal selection, so no stranded or frozen check
    -- would ever end the wait (hvm20 g50: 13.7 min). Drive to the nearest
    -- dry square and wait there (steering.lua drives to _pp_hold_spot).
    local _pp_ashore = false
    if C.ATTACK_PP_HOLD_ASHORE and not info.inboat then
      local tmx = bit.rshift(info.tankx, 8)
      local tmy = bit.rshift(info.tanky, 8)
      if U.ttype(tmx, tmy) == C.T_RIVER then
        local sp = goal._pp_hold_spot
        if not (sp and sp.ashore) then
          local now = state.tick or 0
          local dmx, dmy = require("pathfinder").find_dry_land(tmx, tmy, state, now)
          if dmx then
            goal._pp_hold_spot = { mx = dmx, my = dmy, ashore = true }
            print2(string.format("PP_HOLD_ASHORE t=%d pill=(%d,%d) tank=(%d,%d) spot=(%d,%d) man=(%d,%d) man_status=%d",
              now, pmx, pmy, tmx, tmy, dmx, dmy, bit.rshift(info.man_x or 0, 8),
              bit.rshift(info.man_y or 0, 8), info.man_status or -1))
          end
        end
        _pp_ashore = goal._pp_hold_spot ~= nil
      end
    end
    -- C.ATTACK_PP_HOLD_SAFE_SPOT: wait on the wait_for_lgm spot, not in
    -- place (steering.lua drives there). nil = brake where we are.
    if C.ATTACK_PP_HOLD_SAFE_SPOT and not _pp_ashore then
      local tmx = bit.rshift(info.tankx, 8)
      local tmy = bit.rshift(info.tanky, 8)
      local wmx, wmy, why = require("goals").pick_wait_spot(state, info, tmx, tmy)
      local sp = goal._pp_hold_spot
      if why == "moved" or why == "sticky" then
        if not sp or sp.mx ~= wmx or sp.my ~= wmy then
          goal._pp_hold_spot = { mx = wmx, my = wmy }
          print2(string.format("PP_HOLD_SPOT t=%d pill=(%d,%d) tank=(%d,%d) spot=(%d,%d) why=%s armour=%d",
            state.tick or 0, pmx, pmy, tmx, tmy, wmx, wmy, why, info.armour or -1))
        end
      elseif sp and not (sp.mx == tmx and sp.my == tmy) then
        -- Here is safe (or no safe tile): stop where we are.
        goal._pp_hold_spot = nil
        print2(string.format("PP_HOLD_SPOT t=%d pill=(%d,%d) tank=(%d,%d) spot=none why=%s",
          state.tick or 0, pmx, pmy, tmx, tmy, why))
      end
    end
    return  -- hold, don't advance plan_position until LGM is back
  end
  goal._pp_hold_since = nil
  goal._pp_hold_spot = nil
  goal._pp_hold_print = nil

  -- Only log on substate transitions (avoid spamming every tick)
  if goal.substate ~= goal._last_logged_sub then
    goal._last_logged_sub = goal.substate
    if BRAIN_DEBUG_MODE then
      print(string.format(TAG .. " [ATTACK] substate=%s pill=(%d,%d)", goal.substate, pmx, pmy))
    end
  end

  -- Track whether the LGM was dead when this pill take started.
  -- If it was dead and then respawns (transitions to ground/intank),
  -- abort pre-engage substates so the bot can go pick up the builder
  -- instead of continuing a take it started without one.
  if not goal._lgm_was_dead_at_start then
    goal._lgm_was_dead_at_start = (info.man_status == C.LGM_DEAD)
  end
  if goal._lgm_was_dead_at_start
     and info.man_status ~= C.LGM_DEAD
     and PRE_ENGAGE_SUBS[goal.substate] then
    print(string.format(TAG .. " ATTACK: aborting pre-engage (%s) — LGM respawned mid-take (status=%d)",
      goal.substate, info.man_status))
    print2(string.format("ATTACK_ABORT_LGM_RESPAWN sub=%s man_status=%d pill=(%d,%d)",
      goal.substate, info.man_status, pmx, pmy))
    clear_attack_goal(state, "LGM respawned mid-take")
    return
  end

  -- Look up pill
  local pill = M.find_pill_at(world, pmx, pmy)
  -- HAUL_SPLIT_AIM_HOLD_EARLIER: the take left aim with an aim-hold mark on
  -- it; drop the mark (and print AIM_HOLD why=none).
  if goal._aim_hold and goal.substate ~= "aim" then
    require("goals").aim_hold_mark(goal, nil, now, pill, info)
  end

  -- PPT eligibility is decided ONCE at goal start (plan_position's
  -- scan-once block sets _is_ppt from the initial pill HP). We used
  -- to re-check every tick and demote shoot_pill -> engage if the
  -- pill dropped below threshold mid-attack — that produced a
  -- jarring "I was about to fire and now I'm in the wrong substate
  -- with the wrong aim point and the shield wall still up" moment
  -- that lost shots. Since we already paid the PPT setup cost
  -- (built shield walls, picked corner aim), riding it out for the
  -- rest of the kill is the right call. The non-PPT engage path
  -- only makes sense as the INITIAL choice for a low-HP pill.

  -- The fresh-entry clear inside plan_position is gated by
  -- _plan_position_cleared so it doesn't re-run every tick we sit there. But
  -- that flag MUST reset once we leave plan_position, or a SECOND pass
  -- (plan_position -> aim -> shoot_pill -> swerve -> plan_position) skips the
  -- clear and inherits the first attack's stale _wall_build_list / _is_ppt /
  -- _aim_locked / _shield_scan — which makes the re-entry build_walls stall.
  if goal.substate ~= "plan_position" then goal._plan_position_cleared = nil end

  -- ══════════════════════════════════════════════════════════════════
  -- plan_position: full terrain analysis to find best attack spot
  -- ══════════════════════════════════════════════════════════════════
  -- _plan_position_cleared gates a once-per-episode clear; it MUST reset when we
  -- leave plan_position, or a second pass (plan_position -> aim -> shoot_pill ->
  -- swerve -> plan_position) inherits the first attack's stale _wall_build_list /
  -- _is_ppt / _aim_locked / _shield_scan and the re-entry build_walls stalls.
  if goal.substate ~= "plan_position" then goal._plan_position_cleared = nil end
  -- A re-pick (human_decoy_repick / ally_spot_repick) that left
  -- plan_position without a standoff_picked call is over: drop its flags, so
  -- a later pick from another cause is not counted as the re-pick.
  if goal.substate ~= "plan_position" and goal._repick_pending then
    goal._repick_pending = nil
    goal._hd_hard = nil
  end

  if goal.substate == "plan_position" then
    -- Fresh-entry cleanup: an earlier attack on this same pill (or any
    -- prior goal-of-the-same-target round-trip) can leave stale shield
    -- planning hanging on the goal struct.  goal.substate=plan_position
    -- is the canonical fresh-start state for attack_pill, so wipe the
    -- shield + scan + wall-build artifacts here before we recompute.
    -- Re-entries within the same goal (we stayed in plan_position across
    -- ticks) are idempotent — goal.scan_spots is what gates the
    -- expensive re-scan below, and this runs even on the first tick of
    -- the substate, which is the worst case (one extra nil assignment
    -- batch per tick of plan_position).
    if not goal._plan_position_cleared then
      goal._shield_scan         = nil
      goal._shield_scan_pending = nil
      goal._wall_build_list     = nil
      goal._wall_build_idx      = nil
      goal._wall_build_done     = nil
      goal._aim_locked          = nil
      goal._is_ppt              = nil
      goal._kill_rush           = nil
      goal._kill_rush_decided   = nil
      goal._hardline_abort      = nil
      goal._hardline_mx         = nil
      goal._hardline_my         = nil
      goal._hardline_bad        = nil
      goal._trees_for_walls     = nil
      goal._ally_cut            = nil
      goal.scan_spots           = nil
      goal.standoff_mx          = nil
      goal.standoff_my          = nil
      goal.standoff_fx          = nil
      goal.standoff_fy          = nil
      goal.approach_fx          = nil
      goal.approach_fy          = nil
      goal.approach_mx          = nil
      goal.approach_my          = nil
      goal._chosen_deg          = nil
      goal.aim_wx               = nil
      goal.aim_wy               = nil
      goal.aim_idx              = nil
      goal.through_walls        = nil
      goal._plan_show_tick      = nil
      goal._plan_logged         = nil
      goal._plan_position_cleared = true
    end

    -- ── kill_hardline fast path ───────────────────────────────────────
    -- A 1-HP pill that hasn't been provoked is a free kill: hand off to the
    -- dedicated kill_hardline substate, which navs to a tile beside the pill
    -- and fires on every clear shot (through trees) until it's dead. Gated on:
    -- pill HP == 1, armour > ATTACK_RUSH_MIN_ARMOUR (soak the return fire),
    -- and pill anger <= ATTACK_RUSH_MAX_ANGER. Decided ONCE per goal.
    if not goal._kill_rush_decided then
      goal._kill_rush_decided = true
      local php    = pill and pill.health or 0
      local panger = pill and pill.anger  or 0
      -- A charge-now that already fell back from kill_hardline stays careful.
      if php == 1 and not goal._charge_now_careful
         and info.armour >= (C.ATTACK_RUSH_MIN_ARMOUR or 5)
         and panger <= (C.ATTACK_RUSH_MAX_ANGER or 0.34)
         -- Blitz-only: a 1-HP rush is a solo attack unless the blitz already
         -- went GO, so it is not taken (BLITZ_ONLY_ABORT would drop it).
         and not (squad.blitz_only(state) and not goal._blitz_committed)
         and U.rdist(bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8), pmx, pmy) <= (C.HARDLINE_ENGAGE_RANGE or 10) then
        goal._kill_rush = true
        goal.substate   = "kill_hardline"
        if BRAIN_DEBUG_MODE then print(string.format(TAG .. " KILL-HARDLINE: pill@(%d,%d) hp=1 armour=%d anger=%.2f", pmx, pmy, info.armour, panger)) end
        return
      end
    end

    -- Only scan once, reuse stored results for drawing
    if not goal.scan_spots then
      goal._scan_tank_mx = tmx
      goal._scan_tank_my = tmy

      local _t_pp0 = BRAIN_PROFILE and clock_us() or 0
      -- Per-pill cache of the plan_position angle sweep result.  Reusing
      -- a cached sweep up to 5 s (250 ticks @ 50 Hz) old skips the
      -- ~9 ms evaluate_pill_difficulty call entirely on re-entry.
      -- Pills move slowly enough (anger decays over hundreds of ticks,
      -- ownership flips are rare mid-take) that 5 s of staleness is
      -- acceptable; downstream shield scan + standoff selection still
      -- run fresh each time, picking up wall/blocker changes.
      -- Capacity-tier pp_spread: this is the heaviest single scan in
      -- the brain (~9 ms at 5° × 72 angles). It always keeps all 72
      -- angles at 5°; the tier only spreads them over more ticks
      -- (see M.advance_pill_eval_chunk). Cache hit path skips it.
      -- Chunked plan_position angle sweep. State lives in
      -- state._pill_eval_progress[pid]; result lands in
      -- state._pill_eval_cache[pid] (TTL 250 ticks). No background
      -- pre-caching — only the committed pill gets swept.
      local pid = goal.target_id
      local best_score, spots
      local status = M.advance_pill_eval_chunk(state, world, info, tmx, tmy, pid, pill)
      -- Sweep abandoned (chunk budget-killed PP_CHUNK_KILL_TRIES times, or the
      -- pill is still inside its blacklist window): there is no plan to be had
      -- for this take, so drop the goal instead of re-entering plan_position
      -- every tick. eval_attack_pill skips the pill while the window lasts, so
      -- pick_goal moves on to another target.
      if status == "blacklisted" then
        clear_attack_goal(state, string.format(
          "plan_position: pill#%s angle sweep abandoned (tick-budget kills)", tostring(pid)))
        return
      end
      -- Plan-trace overlay: stamp every gate so the screen can show
      -- exactly where the chain falls off. Reset at substate entry.
      if BRAIN_DEBUG_MODE then
        state._plan_trace = {
          tick = state.tick or 0,
          pid = pid, pmx = pmx, pmy = pmy,
          chunk_status = status,
        }
        if state._pill_eval_progress and state._pill_eval_progress[pid] then
          state._plan_trace.chunk_deg = state._pill_eval_progress[pid].deg_cursor
        end
      end
      if status == "cached" or status == "done" then
        local cached = state._pill_eval_cache and state._pill_eval_cache[pid]
        if cached then
          best_score = cached.best_score
          spots      = cached.spots
        end
        if BRAIN_PROFILE_LOG and status == "cached" then
          opt.append("optimize.log", string.format(
            "  [as] plan_position CACHE HIT pid=%s pill=(%d,%d)",
            tostring(pid), pmx, pmy))
        end
      end
      -- if status == "in_progress", spots stays nil and the gate below
      -- skips the rest of plan_position setup. Re-enters next tick.
      -- Only proceed with the rest of plan_position setup if the angle
      -- sweep is complete (cache hit OR final chunk just landed).
      -- Otherwise spots is nil — chunking still in progress; the goal
      -- re-enters plan_position next tick and continues the sweep.
      if spots then
      -- DIAG_PP_GATE: pin down which path lit `spots` so we can tell
      -- a fresh completed sweep apart from a stale-cache hit.
      -- status is "done" (just-completed this tick) or "cached"
      -- (prior sweep within 250-tick TTL).  deg_cursor (if any) shows
      -- where the in-flight sweep was — useful for spotting "cache hit
      -- while a separate in-progress sweep was visible".
      do
        local _deg = "-"
        if state._pill_eval_progress and state._pill_eval_progress[pid] then
          _deg = tostring(state._pill_eval_progress[pid].deg_cursor)
        end
        print2(string.format(
          "DIAG_PP_GATE pid=%s pill=(%d,%d) status=%s in_flight_deg=%s n_spots=%d",
          tostring(pid), pmx, pmy, tostring(status), _deg, #spots))
      end
      -- (goal.scan_spots = spots is set AT THE END of this block — see
      -- the matching assignment just before the `end` below.  If we set
      -- it here, a tick_budget_exceeded abort mid-flow would leave the
      -- substate stuck: scan_spots set → next tick skips this block →
      -- greens/best never re-run, _shield_scan_pending never set.
      -- Deferring the gate-bit until ALL the setup is done makes the
      -- whole block idempotent across budget aborts — the cache in
      -- state._pill_eval_cache survives, so re-entry just re-runs
      -- greens/best from the same cached spots.)
      -- plan-trace: count spots + LOS subset
      if BRAIN_DEBUG_MODE and state._plan_trace then
        local _t = state._plan_trace
        _t.spots_n = #spots
        local _los_n = 0
        for _, _s in ipairs(spots) do if _s.has_los then _los_n = _los_n + 1 end end
        _t.spots_los = _los_n
      end
      if BRAIN_PROFILE_LOG then
        opt.append("optimize.log", string.format(
          "  [as] plan_position eval_pill=%.3f ms pill=(%d,%d)",
          (clock_us() - _t_pp0) / 1000, pmx, pmy))
      end

      -- Step 1: apply influence bonus/penalty to all LOS spots.
      --   friendly territory (influence > 0): -5 (cheaper)
      --   hostile territory  (influence < 0): +5 (more expensive)
      -- Stored as adj_score for all subsequent ranking.
      for _, s in ipairs(spots) do
        if s.has_los then
          s._influence = cpf.influence_at(s.mx, s.my)
          local infl_adj = 0
          if s._influence > 0 then infl_adj = -5
          elseif s._influence < 0 then infl_adj = 5
          end
          s._infl_adj = infl_adj
          s._adj_score = (s.total_score or 999) + infl_adj
          -- Step 1b: the human-decoy costs (C.HUMAN_DECOY_AWARE).  Set, or
          -- cleared when the flag has gone (the spots are a shared cache),
          -- and added to adj_score here and to the travel rank in step 4.
          if state._human_decoy or s._hd_cost ~= nil then
            s._hd_cost, s._hd_space, s._hd_behind, s._hd_dsh, s._hd_dsp, s._hd_dhp =
              M.human_decoy_cost(state, pmx, pmy, s.cx, s.cy)
            s._hd_dij = nil
            if s._hd_cost then s._adj_score = s._adj_score + s._hd_cost end
          end
        end
      end
      if BRAIN_DEBUG_MODE and state._plan_trace then state._plan_trace.passed_influence = true end

      -- Committed blitz soldier re-planning after a blocked line, or a blitz
      -- commander (C.BLITZ_CMDR_SPOT_MARGIN: margin only): drop spots
      -- that fail the LOS margin or sit on the commander's standoff (nil = no
      -- filter; see blitz_soldier_replan_filter). Solo takes: always nil.
      local bz_skip, bz_aims = blitz_soldier_replan_filter(state, goal, world, spots, pmx, pmy)
      -- C.BLITZ_NOSPOT_RENEGOTIATE: a soldier's own pick on the blitz pill
      -- keeps SQUAD_BLITZ_CLASH_TILES from the commander's and allies' spots.
      -- Every LOS spot clashes = no spot of our own; drop the goal and
      -- negotiate again.
      do
        local az_skip, az_los, az_n = M._blitz_ally_spot_filter(state, goal, spots, info.player_number or -1)
        if az_skip and az_n > 0 then
          if az_n >= az_los then
            clear_attack_goal(state, string.format("blitz: every own spot (%d) clashes with a squad spot, renegotiate", az_los))
            return
          end
          bz_skip = bz_skip or {}
          for s in pairs(az_skip) do bz_skip[s] = true end
        end
      end
      -- C.STANDOFF_NO_WATER: a cached spot on a boat / deep sea square, or on a
      -- river square while the pill is not nearly dead, is skipped, so the
      -- next best spot is taken (none left = the no-candidates path below).
      if C.STANDOFF_NO_WATER then
        for _, s in ipairs(spots) do
          if s.has_los and s.mx and ST.skip(state, "plan_position", s.mx, s.my, pill, pid) then
            bz_skip = bz_skip or {}
            bz_skip[s] = true
          end
        end
      end
      -- 2026-10-14 (Andrew, PR #510 review item 3): the ally rule and the
      -- decoy re-pick's hard rule (M.standoff_spot_level).  The LOS spots
      -- above the lowest level there is are skipped; with every spot at
      -- level 1 or 2 the pick is as before.
      do
        local allies = M.standoff_allies(info, state)
        if allies or goal._hd_hard then
          local lo_lv, lvs = 2, {}
          for _, s in ipairs(spots) do
            if s.has_los and s.mx and not (bz_skip and bz_skip[s]) then
              local lv = M.standoff_spot_level(state, allies, pmx, pmy, s.mx, s.my, s.cx, s.cy)
              lvs[s] = lv
              if lv < lo_lv then lo_lv = lv end
            end
          end
          if lo_lv < 2 then
            local n_out = 0
            for s, lv in pairs(lvs) do
              if lv > lo_lv then
                bz_skip = bz_skip or {}
                bz_skip[s] = true
                n_out = n_out + 1
              end
            end
            if n_out > 0 and _G._PRINT2_ENABLED then
              print2(string.format("STANDOFF_ALLY_RULE src=plan_position pill=(%d,%d) ruled_out=%d level=%d hard=%s",
                pmx, pmy, n_out, lo_lv, tostring(goal._hd_hard == true)))
            end
          elseif goal._hd_hard and _G._PRINT2_ENABLED then
            print2(string.format("STANDOFF_ALLY_RULE src=plan_position pill=(%d,%d) every spot is inside the re-pick rule: pick as before",
              pmx, pmy))
          end
        end
      end

      -- Step 2: collect all "green" spots (adj_score < 10 with LOS)
      local greens = {}
      for _, s in ipairs(spots) do
        if s.has_los and not (bz_skip and bz_skip[s]) and s._adj_score and s._adj_score < 10 then
          greens[#greens + 1] = s
        end
      end
      if BRAIN_DEBUG_MODE and state._plan_trace then state._plan_trace.passed_collect = #greens end

      -- Step 3: no greens — pick top-scoring LOS spot + all within 25% of it.
      -- "Within 25%" means adj_score <= top_score * 1.25 (lower is better).
      if #greens == 0 then
        local los_spots = {}
        for _, s in ipairs(spots) do
          if s.has_los and not (bz_skip and bz_skip[s]) then los_spots[#los_spots + 1] = s end
        end
        table.sort(los_spots, function(a, b)
          return (a._adj_score or math.huge) < (b._adj_score or math.huge)
        end)
        if #los_spots > 0 then
          local top_score = los_spots[1]._adj_score or math.huge
          local threshold = top_score * 1.25
          for _, s in ipairs(los_spots) do
            if (s._adj_score or math.huge) <= threshold then
              greens[#greens + 1] = s
            else
              break  -- sorted, so we can stop
            end
          end
        end
      end
      if BRAIN_DEBUG_MODE and state._plan_trace then state._plan_trace.passed_fallback = #greens end

      local best = nil
      if #greens > 0 then
        -- Step 4: rank by real Dijkstra travel cost from the tank.
        -- The bot already maintains a KIND_NORMAL full-map Dijkstra
        -- rooted at its current position, so this is a cached lookup
        -- (no per-spot search) that beats the linear estimate the
        -- shortlist tiebreak used to use.
        local boat = info.inboat and 1 or 0
        for _, s in ipairs(greens) do
          local dij = cpf.dijkstra_lookup_by_kind(cpf.KIND_NORMAL, s.mx, s.my, boat)
          if dij >= 1e29 then
            -- Tile not yet reached by the search (rare on land paths
            -- but possible early in a search or for unreachable spots).
            -- Fall back to the linear estimate so ranking still works.
            dij = cpf.estimate_cost(tmx, tmy, s.mx, s.my, boat)
          end
          s._est = dij
          -- The human-decoy costs ride the travel rank too (step 1b).
          if s._hd_cost then
            s._hd_dij = dij
            s._est = dij + s._hd_cost
          end
        end
        table.sort(greens, function(a, b) return (a._est or math.huge) < (b._est or math.huge) end)
        best = greens[1]
        -- Every spot that the human-decoy costs touched, written out so the
        -- winner can be worked by hand: adj_score decides green (< 10) or the
        -- 25% band, then the lowest rank wins.
        -- One row per spot only with C.HUMAN_DECOY_CAND_LOG; always one
        -- summary line: the winner's row and the number of spots with costs.
        if state._human_decoy and _G._PRINT2_ENABLED then
          local all_rows = C.HUMAN_DECOY_CAND_LOG
          local n_hd = 0
          for gi, s in ipairs(greens) do
            if s._hd_cost then
              n_hd = n_hd + 1
              if all_rows then
                print2(string.format("HUMAN_DECOY_CAND src=plan_position%s (%d,%d) adj %.1f = total %.1f + infl %d + %s | rank %.1f = dij %.1f + hd %.1f",
                  gi == 1 and " WINNER" or "", s.mx, s.my, s._adj_score or 0, s.total_score or 0,
                  s._infl_adj or 0,
                  M.human_decoy_txt(s._hd_cost, s._hd_space, s._hd_behind, s._hd_dsh, s._hd_dsp, s._hd_dhp),
                  s._est or 0, s._hd_dij or 0, s._hd_cost))
              end
            end
          end
          if n_hd > 0 then
            local s = best
            if s._hd_cost then
              print2(string.format("HUMAN_DECOY_CAND src=plan_position WINNER (%d,%d) adj %.1f = total %.1f + infl %d + %s | rank %.1f = dij %.1f + hd %.1f cands=%d",
                s.mx, s.my, s._adj_score or 0, s.total_score or 0, s._infl_adj or 0,
                M.human_decoy_txt(s._hd_cost, s._hd_space, s._hd_behind, s._hd_dsh, s._hd_dsp, s._hd_dhp),
                s._est or 0, s._hd_dij or 0, s._hd_cost, n_hd))
            else
              print2(string.format("HUMAN_DECOY_CAND src=plan_position WINNER (%d,%d) adj %.1f rank %.1f hd none cands=%d",
                s.mx, s.my, s._adj_score or 0, s._est or 0, n_hd))
            end
          end
        end
      end
      -- C.BLITZ_SPOT_RECHECK (Andrew Dec 8 2026): the commander's spot turned
      -- unsafe on the way (M.blitz_spot_recheck).  Keep only the safe
      -- candidates, same ranking; none safe = give the blitz up the same way
      -- as BLITZ_REJECT_NO_SAFE_SPOT below.
      local bsr_filtered, bsr_none_safe = false, false
      do
        local bsr_only = goal._bsr_safe_only
        goal._bsr_safe_only = nil
        if bsr_only and best and C.BLITZ_SPOT_RECHECK and goal._blitz and goal._blitz_cmdr
           and not goal._blitz_solo and not goal._blitz_committed then
          local safe = {}
          for _, s in ipairs(greens) do
            if not M.blitz_spot_unsafe(state, world, pid, s) then safe[#safe + 1] = s end
          end
          if #safe == 0 then
            print2(string.format("BLITZ_SPOT_RECHECK t=%d role=c pill=#%s (%d,%d) no safe spot among %d -> cancel hold=%dt",
              state.tick or 0, tostring(pid), pmx, pmy, #greens, C.PP_BLACKLIST_TICKS or 500))
            if pid ~= nil then
              state._pp_blacklist = state._pp_blacklist or {}
              state._pp_blacklist[pid] = (state.tick or 0) + (C.PP_BLACKLIST_TICKS or 500)
            end
            M.blitz_unsafe_penalty_mark(state, pid, state.tick or 0)
            clear_attack_goal(state, string.format("blitz: spot turned unsafe, no safe standoff among %d spots", #greens))
            return
          end
          if _G._PRINT2_ENABLED then
            print2(string.format("BLITZ_SPOT_RECHECK t=%d role=c pill=#%s repick -> (%d,%d) safe=%d of %d",
              state.tick or 0, tostring(pid), safe[1].mx, safe[1].my, #safe, #greens))
          end
          greens = safe
          best = safe[1]
          bsr_filtered = true
        elseif best and not bsr_only and M.blitz_cmdr_spot_safety_on()
           and goal._blitz and goal._blitz_cmdr
           and not goal._blitz_solo and not goal._blitz_committed then
          -- Fable round 4 finding 2: the first pick keeps only the safe
          -- candidates too (same ranking), so the first re-check does not
          -- force a re-plan.  Same gate as the moved-spot test
          -- (M.blitz_cmdr_spot_safety_on, round 5 finding 8).  None safe = the BLITZ_REJECT_NO_SAFE_SPOT
          -- give-up below (it runs on the full list and logs each spot).
          local safe = {}
          for _, s in ipairs(greens) do
            if not M.blitz_spot_unsafe(state, world, pid, s) then safe[#safe + 1] = s end
          end
          if #safe > 0 then
            if safe[1] ~= best and _G._PRINT2_ENABLED then
              print2(string.format("BLITZ_SAFE_FIRST_PICK t=%d pill=#%s (%d,%d) unsafe -> (%d,%d) safe=%d of %d",
                state.tick or 0, tostring(pid), best.mx, best.my, safe[1].mx, safe[1].my, #safe, #greens))
            end
            greens = safe
            best = safe[1]
            bsr_filtered = true
          else
            bsr_none_safe = true
          end
        end
      end
      -- C.BLITZ_REJECT_NO_SAFE_SPOT (Andrew Dec 8 2026, g06 bot1 t=3930): a
      -- blitz commander whose every candidate is unsafe gives the blitz up.
      -- Clearing the goal closes the call (init.lua sends bcc), so soldiers
      -- drop out ("blitz ended: commander gone"), and pick_goal re-plans.
      -- The pill stays out of the pool for PP_BLACKLIST_TICKS (the same
      -- hold as BLITZ_GO_ABANDON) so the next pick does not re-adopt it.
      if best and not bsr_filtered
         and (M.blitz_reject_no_safe_spot(state, world, goal, greens)
              or (bsr_none_safe and C.BLITZ_SPOT_RECHECK)) then
        print2(string.format("BLITZ_REJECT_NO_SAFE_SPOT t=%d pill=#%s (%d,%d) cands=%d hold=%dt",
          state.tick or 0, tostring(pid), pmx, pmy, #greens, C.PP_BLACKLIST_TICKS or 500))
        if pid ~= nil then
          state._pp_blacklist = state._pp_blacklist or {}
          state._pp_blacklist[pid] = (state.tick or 0) + (C.PP_BLACKLIST_TICKS or 500)
        end
        M.blitz_unsafe_penalty_mark(state, pid, state.tick or 0)
        clear_attack_goal(state, string.format("blitz: no safe standoff among %d spots", #greens))
        return
      end
      if BRAIN_DEBUG_MODE and state._plan_trace then
        state._plan_trace.greens_n = #greens
        if best then
          state._plan_trace.best_mx = best.mx
          state._plan_trace.best_my = best.my
          state._plan_trace.best_score = best.total_score
        end
      end

      -- Log selection
      if BRAIN_DEBUG_MODE then
        print(string.format(TAG .. " PLAN SELECT: greens=%d best=%s score=%.1f",
              #greens,
              best and string.format("(%d,%d) %.1f", best.mx, best.my, best.total_score) or "none",
              best and best.total_score or -1))
      end

      if best then
        goal.standoff_mx = best.mx   -- integer tile for A* nav
        goal.standoff_my = best.my
        goal.standoff_fx = best.cx  -- precise float for charge/engage
        goal.standoff_fy = best.cy
        standoff_picked(state, goal, info)
        goal._chosen_deg = best.deg
        -- The aim point the spot scan proved this spot can hit (pill centre or
        -- one of its corners). It rides the goal in WORLD units as
        -- aim_wx/aim_wy rather than aim_mx/aim_my because init.lua rewrites
        -- aim_mx/aim_my from near-edge geometry on EVERY tick of a non-PPT take,
        -- which would throw the planned corner away before we ever fired.
        goal.aim_wx  = best.aim_wx
        goal.aim_wy  = best.aim_wy
        goal.aim_idx = best.aim_idx
        -- Wall-pass spot (C.ATTACK_PILL_WALL_FALLBACK): its line crosses built
        -- walls, and the take shoots through them.
        goal.through_walls = best.walls or nil
        -- Blitz soldier replan: the aim point that passed the LOS margin.
        local bz_a = bz_aims and bz_aims[best]
        if bz_a then goal.aim_idx, goal.aim_wx, goal.aim_wy = bz_a[1], bz_a[2], bz_a[3] end
        goal._scan_tick = state.tick   -- frame stamp for staged overlay reveal
        -- Approach position: extend line from pill through standoff by
        -- APPROACH_OFFSET. Stored as both float (precise final target)
        -- and clamped integer tile (for the A* path target).
        local dx = best.cx - (pmx + 0.5)
        local dy = best.cy - (pmy + 0.5)
        local d = math.sqrt(dx * dx + dy * dy)
        if d > 0.01 then
          local ux, uy = dx / d, dy / d
          goal.approach_fx = best.cx + ux * C.ATTACK_APPROACH_OFFSET
          goal.approach_fy = best.cy + uy * C.ATTACK_APPROACH_OFFSET
          goal.approach_mx = U.mclamp(math.floor(goal.approach_fx))
          goal.approach_my = U.mclamp(math.floor(goal.approach_fy))
        else
          goal.approach_mx = best.mx
          goal.approach_my = best.my
          goal.approach_fx = best.cx
          goal.approach_fy = best.cy
        end
        if BRAIN_DEBUG_MODE and not goal._plan_logged then
          local n_los = 0
          for _, s in ipairs(spots) do if s.has_los then n_los = n_los + 1 end end
          print(string.format(TAG .. " PLAN: pill@(%d,%d) best=(%d,%d) deg=%d score=%.1f (A=%.1f B=%.0f D=%.0f) candidates=%d",
                pmx, pmy, best.mx, best.my, best.deg, best.total_score,
                best.score_a or 0, best.score_b or 0, best.score_d or 0, n_los))
          goal._plan_logged = true
        end

        -- Protected pill take (PPT) gating: high-HP pills use a tighter
        -- standoff and a slower charge so the wall-shielded angle is
        -- preserved. Determined ONCE here for the lifetime of this
        -- attack_pill goal and stashed on the goal for downstream
        -- substates / steering.
        local pill_hp = pill and pill.health or 0
        goal._is_ppt = pill_hp >= (C.PPT_HEALTH_THRESHOLD or 8)
        -- Force PPT when our armour is low enough that taking return
        -- fire during a charge could be lethal, even on a soft pill:
        --   * armour <= ARMOUR_LOW (15): one or two hits from flee.
        --   * armour <= ARMOUR_MODERATE (25) AND chosen standoff is in
        --     a hot threat zone (>= ARMOUR_MOD_PPT_DANGER): mid-armour
        --     plus dangerous approach corridor.
        if not goal._is_ppt then
          local force_low = info.armour <= (C.ARMOUR_LOW or 15)
          local force_mod = false
          if info.armour <= (C.ARMOUR_MODERATE or 25)
             and goal.standoff_mx and goal.standoff_my then
            local sd = threat.at(goal.standoff_mx, goal.standoff_my)
            if sd >= (C.ARMOUR_MOD_PPT_DANGER or 75) then
              force_mod = true
            end
          end
          -- Angry pill: anger above ~1 hit's worth means it reloads fast and
          -- will punish a bare hardline/non-PPT charge — take the wall shield
          -- even on a soft pill. Gate on a RECENT real hit: a pill at low HP
          -- can't re-heat (any shot kills it), so once it's gone PILL_ANGER_DECAY
          -- ticks without a hit it's known-calm — don't let stale anger force a
          -- wall then (the bot should hardline).
          local _now = state.tick or 0
          local hit_recent = pill and pill.last_hit_tick
            and (_now - pill.last_hit_tick) < (C.PILL_ANGER_DECAY or 3000)
          local force_anger = hit_recent and (pill.anger or 0) > (C.PPT_ANGER_THRESHOLD or 0.34)
          if force_low or force_mod or force_anger then
            goal._is_ppt = true
            local reason = force_low and "LOW_ARMOUR"
                        or force_mod and "MOD_ARMOUR+HOT_STANDOFF"
                        or string.format("ANGRY_PILL(%.2f)", pill and pill.anger or 0)
            if BRAIN_DEBUG_MODE then
              print(string.format(TAG ..
                " ATTACK: forcing PPT (armour=%d hp=%d anger=%.2f reason=%s)",
                info.armour, pill_hp, pill and pill.anger or 0, reason))
            end
          end
        end
        -- Pill-suicider: never a protected take. PPT is the wall-shielded
        -- build-then-fire mode, and a suicider builds no blockers at all, so
        -- force it OFF here (after the force_* overrides, which would otherwise
        -- reinstate it) — that alone routes the whole take down the plain
        -- standoff/charge path: the gather_trees pre-flight and the build_walls
        -- entry are both gated on _is_ppt + _shield_scan. The shield.scan
        -- itself is skipped below (its ~20 ms of tick budget goes unspent).
        --
        -- A HUMAN TEAM-MATE STANDING CLOSE DOES THE SAME THING, and for a
        -- different reason: the wall shield costs trees, a gather detour and a
        -- slow shielded creep, and a person watching from seven squares away
        -- reads all of that as the bot doing nothing. Close to a human the bot
        -- goes straight in. Same effect on the take, same one flag, so it
        -- lands here beside the designated suicider rather than in a branch of
        -- its own; ORDER_HUMAN_NEAR_SUICIDE_TILES = 0 turns it off.
        local human_tiles = C.ORDER_HUMAN_NEAR_SUICIDE_TILES or 0
        local human_near = nil
        if human_tiles > 0 then
          human_near = U.human_ally_near(info, bit.rshift(info.tankx or 0, 8),
                                         bit.rshift(info.tanky or 0, 8), human_tiles)
        end
        goal._human_near = human_near
        -- C.HUMAN_NEAR_WALL_SKIP false (Andrew 2026-12-29): a human near no
        -- longer stops the walls. goal._human_near stays for the blitz wait cap.
        if not C.HUMAN_NEAR_WALL_SKIP then human_near = nil end
        -- PPT_NEVER (Virus horde: it can build and farm; this knob alone stops
        -- its protected take) does the same: the take goes straight in, with no
        -- shield scan and no tree gathering.
        -- HUMAN_NEAR_KEEP_FREE_DBL: a double take that builds nothing keeps
        -- its plan (M.hn_free_dbl).
        goal._hn_dbl = M.hn_free_dbl(state, goal, world, info, human_near) or nil
        if (state.is_pill_suicider or (human_near and not goal._hn_dbl) or C.PPT_NEVER) and goal._is_ppt then
          goal._is_ppt = false
          if BRAIN_DEBUG_MODE then print2(string.format("PPT_SKIP t=%d reason=%s pill=(%d,%d) hp=%d",
            state.tick or 0,
            state.is_pill_suicider and "pill_suicider"
              or human_near and string.format("human_ally_%d_away", human_near)
              or "PPT_NEVER",
            pmx, pmy, pill_hp)) end
        end
        -- An ally decoys this pill (C.HUMAN_DECOY_NO_BLOCKERS): no PPT.
        M.hd_ppt_skip(state, goal, pmx, pmy, pill_hp)
        local scan_radius = goal._is_ppt and C.PPT_STANDOFF
                            or C.ATTACK_PILL_STANDOFF
        -- For PPT, pull the chosen standoff in from 7.4 to 7.0 along the
        -- planner's angle (M.ppt_pull_standoff; a blitz tests the pulled spot).
        M.ppt_pull_standoff(state, world, goal, pill, pmx, pmy, scan_radius)

        -- Defer shield.scan to NEXT tick. The chunk-completion frame
        -- has already paid for the final pill_eval chunk + influence
        -- pass + greens picking; piling shield.scan on top tends to
        -- blow the per-tick budget at low capacity tiers (the budget
        -- hook then raises tick_budget_exceeded mid-influence-pass).
        -- Splitting it across two ticks lets each stage fit naturally.
        --
        -- These two assignments are paired: scan_spots is the gate that
        -- prevents re-entry into the chunked block; pending is the gate
        -- that triggers the deferred shield-scan block.  Setting them
        -- together (and last) makes the whole block idempotent under
        -- budget abort — if we don't reach this point, scan_spots
        -- stays nil and next tick re-runs the cheap re-derivation
        -- (cached chunk, fresh greens/best) without losing the shield
        -- step.
        goal.scan_spots = spots
        -- A pill_suicider never builds blockers, so the shield scan has nothing
        -- to plan: skip it outright (leaving _shield_scan nil, exactly the state
        -- the existing DEMOTED(no-shield) path produces) and keep the standoff
        -- the spot-selection pass just chose. Also saves the scan's tick budget.
        -- A human standing close skips it for the same reason (see the
        -- PPT_SKIP block above): nothing will be built, so nothing needs
        -- planning, and the scan's tick budget goes unspent. So does
        -- PPT_NEVER, and so does a decoy pill (C.HUMAN_DECOY_NO_BLOCKERS).
        goal._shield_scan_pending =
          (not (state.is_pill_suicider or (human_near and not goal._hn_dbl) or C.PPT_NEVER
                or M.hd_no_blockers(state, goal))) or nil
        -- PT2_AFTER_SCAN_SPLIT: a new plan starts a new v2 run
        goal._pt2_split = nil
        goal._pt2_v1_need = nil
        goal._pt2_sfb_off = nil
      else
        if BRAIN_DEBUG_MODE and not goal._plan_logged then
          print(string.format(TAG .. " PLAN: no candidates for pill@(%d,%d), falling back", pmx, pmy))
          goal._plan_logged = true
        end
        local smx, smy = M.pick_standoff(world, info, pill, state)
        -- C.BLITZ_NOSPOT_RENEGOTIATE: the geometric fallback gets the same
        -- clash test as the scan spots.
        if smx then
          local cpn, cdd = M._blitz_spot_clash(
            M._blitz_ally_spots(state, goal, info.player_number or -1), smx + 0.5, smy + 0.5)
          if cpn then
            clear_attack_goal(state, string.format("blitz: fallback standoff (%d,%d) %.2f tiles from p%s's spot, renegotiate",
              smx, smy, cdd, tostring(cpn)))
            return
          end
        end
        goal.standoff_mx = smx
        goal.standoff_my = smy
        standoff_picked(state, goal, info)
        if smx then
          goal.standoff_fx = smx + 0.5
          goal.standoff_fy = smy + 0.5
          local dx = goal.standoff_fx - (pmx + 0.5)
          local dy = goal.standoff_fy - (pmy + 0.5)
          local d = math.sqrt(dx * dx + dy * dy)
          if d > 0.01 then
            local ux, uy = dx / d, dy / d
            goal.approach_fx = goal.standoff_fx + ux * C.ATTACK_APPROACH_OFFSET
            goal.approach_fy = goal.standoff_fy + uy * C.ATTACK_APPROACH_OFFSET
            goal.approach_mx = U.mclamp(math.floor(goal.approach_fx))
            goal.approach_my = U.mclamp(math.floor(goal.approach_fy))
          end
        end
        -- Fallback path: no shield scan needed (no winner from greens).
        -- Pair scan_spots assignment with the end of this branch so the
        -- block is idempotent under budget abort, same as the if-best
        -- branch above.
        goal.scan_spots = spots
        if BRAIN_DEBUG_MODE and state._plan_trace then
          state._plan_trace.no_best_fallback = true
        end
      end
      end -- if spots (chunk done or cache hit)
    end -- if not goal.scan_spots (scan once)

    -- The pick is done (scan_spots set) and found no standoff: a pending
    -- re-pick ends here, with no spot.  Same clear as standoff_picked.
    if goal.scan_spots and not goal.standoff_mx and goal._repick_pending then
      goal._repick_pending = nil
      goal._hd_hard = nil
    end

    -- ── Deferred shield.scan ─────────────────────────────────────────
    -- Runs on the tick AFTER spot selection so the chunk-completion
    -- frame doesn't also have to pay for shield.scan + its post-
    -- processing (which can blow the per-tick budget at low capacity
    -- tiers).  Reads goal.standoff_*/goal._chosen_deg already set by
    -- the spot-selection pass; recomputes scan_radius from goal._is_ppt
    -- (no need to persist it).
    -- _shield_scan_pending is cleared only once the scan has an answer, below.
    -- A budget kill inside shield.scan unwinds the think before that, so the
    -- flag survives and the next tick tries again: the blacklist counts those
    -- tries and gives up after SHIELD_SCAN_BLACKLIST_TRIES. Clearing it here,
    -- before the call, lost the scan to a single kill, and the take went on
    -- with no shield plan, charging with its blocker still in the tank (the
    -- Tutorial's 5A demo bot, whose first scan of each take is cold).
    if goal._shield_scan_pending then
      local scan_radius = goal._is_ppt and C.PPT_STANDOFF
                          or C.ATTACK_PILL_STANDOFF
      local no_builder = (info.man_status == C.LGM_DEAD)
      local _cap = state._capacity
      local _sb_pos  = (_cap and _cap.sb_positions) or 28
      local _sb_step = (_cap and _cap.sb_step)      or 0.5
      if BRAIN_DEBUG_MODE and state._plan_trace then
        state._plan_trace.about_to_shield_scan = true
        state._plan_trace.shield_args = string.format(
          "standoff=(%s,%s) deg=%s fx,fy=(%s,%s) R=%s nb=%s arm=%s sb=%dx%.2f",
          tostring(goal.standoff_mx), tostring(goal.standoff_my),
          tostring(goal._chosen_deg or 0),
          tostring(goal.standoff_fx), tostring(goal.standoff_fy),
          tostring(scan_radius), tostring(no_builder),
          tostring(info.armour), _sb_pos, _sb_step)
      end
      -- Friendly pillboxes we can drop onto buildable shield slots = carried
      -- pills, capped at the per-shield pillbox budget. The shield scorer counts
      -- each as PPT_PILL_WALL_EQUIV walls of cover, so one carried pill can stand
      -- in for a 3-wall shield and the planner won't over-build walls.
      local _num_pill_blockers = math.min(info.carried_pills or 0,
                                          C.PPT_PILL_BLOCKERS_MAX or 2)
      -- Shield-scan cache: shield.scan is ~20ms. A stuck / re-planning bot can
      -- re-enter plan_position every tick (the goal is re-adopted each replan,
      -- which re-sets _shield_scan_pending), recomputing the SAME plan and
      -- burning full CPU every tick — dry bots that can't finish a take sat
      -- here 200-1100 ticks at 34-70ms. Reuse a recent result keyed on the
      -- scan's stable inputs; the key includes pill health + our armour +
      -- standoff, so it busts the instant the situation actually changes
      -- (pill damaged, we moved/took damage, switched pills). Cost is then paid
      -- at most once per SHIELD_SCAN_CACHE_TICKS instead of every tick.
      local _now = state.tick or 0
      local _scan_key = string.format("%d,%d,%d|%s,%s,%s|%s,%s|%s,%s,%s|%d",
        pill.mx, pill.my, pill.health or 0,
        tostring(goal.standoff_mx), tostring(goal.standoff_my),
        tostring(goal._chosen_deg or 0),
        tostring(goal.standoff_fx), tostring(goal.standoff_fy),
        tostring(scan_radius), tostring(no_builder), tostring(info.armour),
        _num_pill_blockers)
      local sscan
      local _sc = state._shield_scan_cache
      -- PT2_AFTER_SCAN_SPLIT: v2 runs on the ticks after v1's scan, in parts
      -- (pt2_attack.split_step). The open run keeps v1's result, so v1 does
      -- not run again on those ticks; a stale run is dropped here.
      local _split_pa = C.PT2_AFTER_SCAN_SPLIT
        and (C.PILLTAKE_V2_EVALUATOR or (BRAIN_DEBUG_MODE and C.PT2_SIDE_BY_SIDE_LOG and not C.BRAIN_DEBUG_NO_FEEDBACK))
        and require("pt2_attack") or nil
      local _split = _split_pa and _split_pa.split_get(goal, pill, _scan_key, _now) or nil
      -- Budget-kill blacklist. A scan the budget hook kills mid-run unwinds
      -- the WHOLE think — no code after the call site executes, so the only
      -- way to notice repeated kills is a marker written BEFORE the call.
      -- After SHIELD_SCAN_BLACKLIST_TRIES incomplete attempts on the same
      -- scan key, stop retrying and take the no-shield plan (sscan = nil is
      -- the existing DEMOTED path) instead of livelocking on a scan that
      -- can't fit the budget. Marker resets when the key changes (pill hp /
      -- our armour / standoff moved) or after SHIELD_SCAN_BLACKLIST_TICKS.
      local _att = state._shield_scan_attempt
      if _att and (_att.key ~= _scan_key
                   or (_now - (_att.tick or 0)) > (C.SHIELD_SCAN_BLACKLIST_TICKS or 250)) then
        _att = nil
        state._shield_scan_attempt = nil
      end
      -- v1's shield.scan: v1's cache, the budget-kill blacklist, or the scan.
      -- A local function so PT2_V2_FIRST can run it after v2 (below).
      local _sc_hit = _sc and _sc.key == _scan_key
         and (_now - (_sc.tick or -1000000)) < (C.SHIELD_SCAN_CACHE_TICKS or 25)
      -- SHIELD_SCAN_SLICED (time mode): the scan runs in slices under the
      -- "split" site's start rule and deadline (pt2_dbl), kept in
      -- goal._sscan_job until done. It starts again only on a new scan key;
      -- its result is cached with its start tick. No budget-kill blacklist:
      -- a kill puts the unit back and the scan goes on next tick.
      -- Returns shield.SCAN_WAIT until done.
      local function _v1_scan_sliced()
        local PDm = require("pt2_dbl")
        local job = goal._sscan_job
        if job and job.key ~= _scan_key then
          print2(string.format("SHIELD_SCAN_SLICE_RESTART t=%d pill=(%d,%d) start=%d slices=%d why=key",
            _now, pmx, pmy, job.t0, job.slices or 0))
          job = nil
        end
        if not job then
          job = { key = _scan_key, t0 = _now, waits = 0, args = { n = 15,
            pill, world, goal.standoff_mx, goal.standoff_my, goal._chosen_deg or 0,
            goal.standoff_fx, goal.standoff_fy, scan_radius, no_builder, info.armour,
            _sb_pos, _sb_step, _num_pill_blockers,
            state.banned_pill_angles and state.banned_pill_angles[pmy * 256 + pmx] or nil,
            state.tick or 0 } }
          goal._sscan_job = job
        end
        local t = PDm._tstore(state)
        if t.mark_tick.split ~= _now then PDm.time_mark(state, "split", _now) end
        if not PDm.time_free_ok(state, "split") then
          job.waits = job.waits + 1
          return shield.SCAN_WAIT
        end
        local dl = PDm.v2_deadline(state, "split")
        local stop = dl - (C.PT2_SLICE_MIN_FREE_MS or 0) * 1000
        PDm.v2_open(state, true)
        local t0 = clock_us()
        local r = shield.scan_slice(job, stop)
        local us = clock_us() - t0
        PDm.v2_open(state, false)
        PDm.v2_add_us(state, us)
        job.us = (job.us or 0) + us
        if r == shield.SCAN_WAIT then
          -- the slice ran to the deadline
          if dl ~= math.huge then PDm.time_dl_used(state, "split") end
          return r
        end
        goal._sscan_job = nil
        print2(string.format("SHIELD_SCAN_SLICE t=%d pill=(%d,%d) start=%d ticks=%d slices=%d units=%d kills=%d restarts=%d starts=%d waits=%d ms=%.2f",
          _now, pmx, pmy, job.t0, _now - job.t0 + 1, job.slices or 0, job.units or 0, job.kills or 0,
          job.restarts or 0, job.starts or 0, job.waits, (job.us or 0) / 1000))
        state._shield_scan_cache = { key = _scan_key, result = r, tick = job.t0 }
        return r
      end
      local _sliced = C.SHIELD_SCAN_SLICED and C.PT2_SLICE_BY_TIME
      local function _v1_scan()
        if _sc_hit then return _sc.result end
        if _sliced then
          local _ok, r = xpcall(_v1_scan_sliced, debug.traceback)
          if _ok then return r end
          local msg = tostring(r)
          if msg:find("tick_budget_exceeded", 1, true) then error(r, 0) end
          goal._sscan_job = nil
          if BRAIN_DEBUG_MODE and state._plan_trace then
            state._plan_trace.shield_err = msg
          end
          print(TAG .. " SHIELD SCAN CRASH:\n" .. msg)
          return nil
        end
        if _att and (_att.count or 0) >= (C.SHIELD_SCAN_BLACKLIST_TRIES or 2) then
          if BRAIN_DEBUG_MODE and state._plan_trace then
            state._plan_trace.shield_blacklisted = true
          end
          print2(string.format(
            "SHIELD_SCAN t=%d pill=(%d,%d) BLACKLISTED after %d budget-killed attempts -- no-shield plan",
            _now, pmx, pmy, _att.count))
          return nil
        end
        if _att then
          _att.count = (_att.count or 0) + 1
          _att.tick  = _now
        else
          state._shield_scan_attempt = { key = _scan_key, count = 1, tick = _now }
        end
        local _ok, sscan_or_err = xpcall(function()
          return shield.scan(pill, world,
                             goal.standoff_mx, goal.standoff_my,
                             goal._chosen_deg or 0,
                             goal.standoff_fx, goal.standoff_fy,
                             scan_radius, no_builder, info.armour,
                             _sb_pos, _sb_step, _num_pill_blockers,
                             -- Banned approach angles on THIS pill. The 5-degree
                             -- sweep already honours them; without passing them
                             -- here the shield scan nudges the standoff several
                             -- degrees along the standoff circle and lands back
                             -- inside the bucket the take just banned, so the
                             -- same spot gets "tried" twice and the take burns
                             -- its SANITY_PILL_REPLANS_MAX budget on one line
                             -- (20260901_032030 bot0: banned 140..150 at t=506,
                             -- deg=146.25 adopted at t=510, banned again t=531;
                             -- 146.25 is not a multiple of 5 -- that is the tell
                             -- that it came from the scan's nudge, not the sweep).
                             state.banned_pill_angles
                               and state.banned_pill_angles[pmy * 256 + pmx]
                               or nil,
                             state.tick or 0)
        end, debug.traceback)
        if _ok then
          state._shield_scan_attempt = nil
          state._shield_scan_cache = { key = _scan_key, result = sscan_or_err, tick = _now }
          return sscan_or_err
        else
          local msg = tostring(sscan_or_err)
          -- Re-raise budget abort so the brain runtime sees its own signal
          -- and aborts the tick properly (the attempt marker survives —
          -- that's the blacklist counting the kill). Only catch genuine
          -- shield-scan bugs (everything else).
          if msg:find("tick_budget_exceeded", 1, true) then
            error(sscan_or_err)
          end
          -- Genuine crash, not a budget kill: the attempt DID complete
          -- (just badly) — clear the marker so the blacklist stays a
          -- budget-kill detector only.
          state._shield_scan_attempt = nil
          if BRAIN_DEBUG_MODE and state._plan_trace then
            state._plan_trace.shield_err = msg
          end
          print(TAG .. " SHIELD SCAN CRASH:\n" .. msg)
          return nil
        end
      end
      -- PT2_V2_FIRST: v2 runs first and v1's scan only when v2 has no plan of
      -- its own (pt2_attack.v2_first / v1_needed). _v1_later: v1 is still to
      -- run. goal._pt2_v1_need: v2 already said no on this scan key, so a
      -- budget kill in that scan goes straight back to the scan.
      local _pa = require("pt2_attack")
      local _v1_only = goal._pt2_v1_need ~= nil and goal._pt2_v1_need == _scan_key
      local _v1_later = false
      if _v1_only then
        sscan = _v1_scan()
        if sscan == shield.SCAN_WAIT then goto shield_split_wait end
      elseif _split then
        sscan = _split.sscan
        _v1_later = _split.v1_later or false
      elseif not _sc_hit and _pa.v2_first(goal) then
        _v1_later = true
      else
        sscan = _v1_scan()
        if sscan == shield.SCAN_WAIT then goto shield_split_wait end
      end
      -- PT2_AFTER_SCAN_SPLIT and C.SHIELD_SCAN_PENDING_SURVIVES_V2 (v2 in one
      -- go): the flag stays until goal._shield_scan is set below, so a budget
      -- kill in v2 keeps the take in its plan (pt2_attack.one_go).
      local _keep_pending = require("pt2_attack").keeps_pending(_split_pa) or _v1_later
      if not _keep_pending then goal._shield_scan_pending = nil end
      if BRAIN_DEBUG_MODE and state._plan_trace then
        local _t = state._plan_trace
        _t.shield_ran = true
        if sscan and sscan.candidates then
          _t.shield_cands_n = #sscan.candidates
          _t.shield_path = "lua"
        else
          _t.shield_cands_n = 29
          _t.shield_path = "C"
        end
        _t.shield_no_builder = no_builder
        if sscan and sscan.best then
          local b = sscan.best
          _t.shield_best_score = b.score or 0
          _t.shield_best_aim_idx = b.best_aim_idx
          local aim = b.best_aim_idx and b.aims and b.aims[b.best_aim_idx]
          if aim then
            _t.shield_actual_n = aim.blockers and #aim.blockers or 0
            _t.shield_pots_n   = aim.potential_blockers
                                 and #aim.potential_blockers or 0
          else
            _t.shield_actual_n = 0
            _t.shield_pots_n   = 0
          end
          _t.shield_score_act = b.score_actual
          _t.shield_score_pot = b.score_potential
          _t.shield_score_nb  = b.score_neighbor
        else
          _t.shield_best_score = nil
          _t.shield_actual_n = 0
          _t.shield_pots_n   = 0
        end
      end
      -- Pill take v2 (pt2_attack.lua). Master off: in a debug run, v2 runs on
      -- the same inputs and logs PT2_CMP; sscan comes back unchanged. Master
      -- on (C.PILLTAKE_V2_EVALUATOR): v2's safe plan replaces v1's.
      if (C.PILLTAKE_V2_EVALUATOR or (BRAIN_DEBUG_MODE and C.PT2_SIDE_BY_SIDE_LOG and not C.BRAIN_DEBUG_NO_FEEDBACK)) and not _v1_only then
        local _a = {
          state = state, goal = goal, info = info, world = world, pill = pill,
          sscan = sscan, no_builder = no_builder, npb = _num_pill_blockers,
          radius = scan_radius, now = now, v1_later = _v1_later }
        -- PT2_LOW_ARMOUR_COVER: the rule for this plan (pt2_attack.low_arm_begin),
        -- before v2's build_inp reads it
        if C.PT2_LOW_ARMOUR_COVER then _pa.low_arm_begin(state, goal, info, pill, blitz_2plus) end
        if _split_pa then
          -- the plan tick runs v1 only (with PT2_V2_FIRST, nothing); v2's
          -- parts run on the next ticks.
          -- Until the run is done the take waits in its plan, as it does
          -- before v1's answer.
          local _out, _ready = _split_pa.split_step(_split, _a, _scan_key)
          if not _ready then goto shield_split_wait end
          sscan = _out
        else
          sscan = require("pt2_attack").one_go(_a, _scan_key)
        end
        -- PT2_LOW_ARMOUR_COVER: at low armour on a healthy pill, a take with
        -- no v2 plan that reaches PT2_LOW_ARMOUR_COVER_SHOTS per pill is not
        -- possible: no v1 fallback, the take ends and pool 6 rejects the pill
        -- (pt2_attack.low_arm_pool), so the bot refuels instead.
        if goal._pt2_lac and C.PILLTAKE_V2_EVALUATOR and goal._is_ppt and _pa.v1_needed(sscan) then
          if _split_pa then _split_pa.split_done(goal) end
          clear_attack_goal(state, "abort@plan_position — "
            .. _pa.low_arm_fail(state, goal, info, pill, now, "no_plan"))
          return
        end
        -- PT2_V2_FIRST: v2 found no safe point, erred or gave up: v1's scan
        -- now, and the take goes on with v1's answer, as in the old order.
        if _v1_later and _pa.v1_needed(sscan) then
          if _split_pa then _split_pa.split_done(goal) end
          goal._pt2_v1_need = _scan_key
          sscan = _v1_scan()
          if sscan == shield.SCAN_WAIT then goto shield_split_wait end
        end
        -- v2 picked another pill of the target's group to shoot (its chain
        -- kills the target too): this take now aims at that pill.
        if sscan and sscan.pt2_retarget and sscan.pill then
          pill = sscan.pill
          pmx, pmy = pill.mx, pill.my
        end
      end
      if sscan and (not sscan.best or (sscan.best.score or 0) <= 0) then
        if BRAIN_DEBUG_MODE then
          local why = no_builder and "LGM dead and no existing cover"
                                  or "no usable cover geometry (own shot blocked too)"
          print(TAG .. " ATTACK: " .. why .. " — demoting to no-shield")
        end
        goal._is_ppt = false
        sscan = nil
      end
      if sscan then
        sscan.created_tick = now
        -- approach_skip.shield_check: which planned squares are pill drops
        if sscan.num_pill_blockers == nil then sscan.num_pill_blockers = _num_pill_blockers end
      end
      if M.hn_dbl_check(state, goal, sscan) then sscan = nil end
      goal._shield_scan = sscan
      goal._pt2_v1_need = nil
      if _keep_pending then goal._shield_scan_pending = nil end
      if _split_pa then _split_pa.split_done(goal) end
      print2(string.format("SHIELD_SCAN t=%d pill=(%d,%d) blitz=%s result=%s path=%s cands=%s best_score=%s",
        now, pmx, pmy, tostring(goal._blitz or false),
        sscan and "ok" or "DEMOTED(no-shield)",
        (sscan and sscan.candidates) and "lua" or "C",
        (sscan and sscan.candidates) and #sscan.candidates or "-",
        (sscan and sscan.best and sscan.best.score) or 0))
      if sscan and sscan.best then
        local w = sscan.best
        -- Belt and braces on top of the filter inside shield.scan: never adopt a
        -- winner whose 5-degree bucket is banned on this pill. If one ever gets
        -- through (a cached scan from before the ban, a future scoring path that
        -- builds its own ring), keep the sweep's standoff -- unbanned by
        -- construction -- and say so.
        local _wb = state.banned_pill_angles
                    and state.banned_pill_angles[pmy * 256 + pmx]
        if _wb and w.deg then
          local _bucket = math.floor((w.deg % 360) / 5) * 5
          local _exp = _wb[_bucket]
          if _exp and (state.tick or 0) < _exp then
            print2(string.format("SHIELD_BAN_SKIP t=%d pill=(%d,%d) deg=%.2f bucket=%d banned_until=%d -- keeping sweep standoff (%s,%s) deg=%.2f",
              state.tick or 0, pmx, pmy, w.deg, _bucket, _exp,
              tostring(goal.standoff_mx), tostring(goal.standoff_my),
              goal._chosen_deg or 0))
            w = nil
          end
        end
        -- C.STANDOFF_NO_WATER, belt and braces on top of the scans' own
        -- filters (shield.scan, its C path, pill take v2's standable): never
        -- adopt a winner on a boat / water square; keep the sweep standoff.
        if w and w.mx and ST.skip(state, "shield_adopt", w.mx, w.my, pill, goal.target_id) then
          w = nil
        end
        -- A blitz tests the shield winner too (Andrew Dec 8 2026, "just test
        -- the moved spot too"): unsafe = keep the sweep standoff.
        if w and w.cx and M.blitz_moved_spot_unsafe(state, world, goal, "BLITZ_MOVED_SPOT_UNSAFE",
             "shield_adopt", goal.standoff_fx, goal.standoff_fy, w.cx, w.cy) then
          w = nil
        end
        if w and w.cx and M.blitz_cmdr_spot_blocked(state, goal, world, w, pmx, pmy, now) then
          w = nil
        end
        if w then
        if BRAIN_DEBUG_MODE then
          local n_blockers = 0
          if w.best_aim_idx and w.aims[w.best_aim_idx] then
            n_blockers = #w.aims[w.best_aim_idx].blockers
          end
          print(string.format(TAG .. " SHIELD: replacing standoff (%d,%d)->(%d,%d) deg %.1f->%.1f score=%d blockers=%d (aim=%d)",
                goal.standoff_mx, goal.standoff_my, w.mx, w.my,
                goal._chosen_deg or 0, w.deg, w.score,
                n_blockers, w.best_aim_idx or 0))
        end
        goal.standoff_mx = w.mx
        goal.standoff_my = w.my
        goal.standoff_fx = w.cx
        goal.standoff_fy = w.cy
        goal._chosen_deg = w.deg
        goal._scan_tick = state.tick
        local dxn = w.cx - (pmx + 0.5)
        local dyn = w.cy - (pmy + 0.5)
        local dn  = math.sqrt(dxn * dxn + dyn * dyn)
        if dn > 0.01 then
          local ux, uy = dxn / dn, dyn / dn
          goal.approach_fx = w.cx + ux * C.ATTACK_APPROACH_OFFSET
          goal.approach_fy = w.cy + uy * C.ATTACK_APPROACH_OFFSET
          goal.approach_mx = U.mclamp(math.floor(goal.approach_fx))
          goal.approach_my = U.mclamp(math.floor(goal.approach_fy))
        end
        -- Pill take v2: the tank waits for its walls at the hold point (on
        -- the same bearing, where no pill hits it with the cover that
        -- stands now), not at the approach point.
        if sscan.pt2 and sscan.hold and sscan.hold.safe then
          goal.approach_fx, goal.approach_fy = sscan.hold.fx, sscan.hold.fy
          goal.approach_mx = U.mclamp(math.floor(goal.approach_fx))
          goal.approach_my = U.mclamp(math.floor(goal.approach_fy))
        end
        local off = shield.fire_aim(w.best_aim_idx or 1)
        goal.aim_mx = pmx + off[1]
        goal.aim_my = pmy + off[2]
        -- The shield scan moved the standoff, so the spot scan's aim is stale.
        -- Keep the world-unit aim in step with the corner the shield picked, or
        -- the GO gate and steering would still be testing the old line.
        goal.aim_wx  = bit.lshift(pmx, 8) + math.floor(off[1] * 256)
        goal.aim_wy  = bit.lshift(pmy, 8) + math.floor(off[2] * 256)
        goal.aim_idx = w.best_aim_idx or 1
        -- C.BLOCKER_MIN_LANE_BRAD: the winner's aim needs a clear lane at least
        -- this wide on both sides, from its firing spot. A narrower lane makes
        -- the finetune chase a gap smaller than one tap (bot3 t=7281). Ban this
        -- angle and plan again, the same way a pill on the line does; after
        -- SANITY_PILL_REPLANS_MAX spots the take is given up.
        local _mlb = C.BLOCKER_MIN_LANE_BRAD or 0
        -- DBL_TAKE_MIN_LANE_BRAD (Andrew Dec 21 2026, hvm23 r01_g05_chew):
        -- a double take (goal._pt2.dblso, pt2_attack.finish) needs the wider
        -- lane. The drive check (pt2_dbl.so_check) asked the same already.
        local _dso = C.PT2_DBL_STANDOFF_CLEAR_SHOT and goal._pt2 and goal._pt2.dblso
        if _dso and (C.DBL_TAKE_MIN_LANE_BRAD or 0) > 0 then _mlb = C.DBL_TAKE_MIN_LANE_BRAD end
        if _mlb > 0 then
          local _ox = math.floor(w.cx * 256 + 0.5)
          local _oy = math.floor(w.cy * 256 + 0.5)
          local _ok, _l, _r, _a0 = M.aim_lane_wide(_ox, _oy, pmx, pmy, world,
                                                   goal.aim_wx, goal.aim_wy, _mlb)
          print2(string.format("SHIELD_LANE t=%d pill=(%d,%d) spot=(%.2f,%.2f) aim=%s angle=%.3f left=%.4f right=%.4f need=%.2f -> %s",
            now, pmx, pmy, w.cx, w.cy, shield.AIM_NAMES[goal.aim_idx] or tostring(goal.aim_idx),
            _a0, _l, _r, _mlb, _ok and "ok" or "narrow, replan"))
          -- C.ORDER_BEATS_SELF_ABANDON: on a person's order the last spot the
          -- take may try is kept (best available) instead of giving up.
          if not _ok and M.order_beats_abandon(state, goal.target_id)
             and (goal._sanity_pill_replans or 0) + 1 >= (C.SANITY_PILL_REPLANS_MAX or 3) then
            print2(string.format("ORDER_BEATS_ABANDON t=%d pill=(%d,%d) narrow lane kept on a person's order (replans=%d)",
              now, pmx, pmy, goal._sanity_pill_replans or 0))
            _ok = true
          end
          -- PT2_DBL_SO_POS_BAN: a double take bans just this standoff point
          -- (pt2_dbl.so_ban), not an angle band, and plans again.
          if not _ok and _dso and C.PT2_DBL_SO_POS_BAN then
            require("pt2_dbl").so_ban(state, world, pill, w.cx, w.cy, now, _dso.goal_pill, "lane")
            local gt = goal._pt2 and goal._pt2.goal_target
            if gt and gt.id ~= nil and (goal.mx ~= gt.mx or goal.my ~= gt.my) then
              goal.mx, goal.my, goal.target_id = gt.mx, gt.my, gt.id
            end
            reset_to_plan_position(state, goal)
            return
          end
          if not _ok then
            local abandon, bucket, tries = blocked_line_replan(state, goal, pmx, pmy, now)
            if bucket then
              print2(string.format("SHIELD_LANE_BAN t=%d pill=(%d,%d) angles=%d..%d replans=%d",
                now, pmx, pmy, (bucket - 5) % 360, (bucket + 5) % 360, tries))
            end
            if abandon then
              print2(string.format("SHIELD_LANE_ABANDON t=%d pill=(%d,%d) after %d replans; off the pool until t=%d",
                now, pmx, pmy, tries, now + (C.PP_BLACKLIST_TICKS or 500)))
              clear_attack_goal(state, "shield scan lane narrower than BLOCKER_MIN_LANE_BRAD on every tried angle")
            end
            return
          end
        end
        end  -- if w (winner not on a banned angle)
      end
      ::shield_split_wait::
    end

    -- Transition to approach after 3 ticks. The old 50-tick (1s) hold was
    -- for letting a human inspect the spot-scoring viz; planning is now
    -- reliable enough that we don't need the pause in normal play. 3 ticks
    -- is enough to be catchable when scrubbing a replay. Bump higher
    -- (e.g. 50 for 1 second) if the scoring viz needs live dwell time.
    if goal.standoff_mx and not goal._shield_scan_pending then
      if not goal._plan_show_tick then
        goal._plan_show_tick = now
      elseif (now - goal._plan_show_tick) >= 3 then
        -- GET_PILL_BLOCKERS (Andrew, 2026-12-04, experiment): the plan is
        -- known; once per take, fetch our worst placed pill(s) as blockers
        -- first (M.gpb_start: a capture_pill with _for_take). M.gpb_end
        -- resumes the take on the same target, back here to plan again.
        if C.GET_PILL_BLOCKERS and not goal._gpb_done
           and M.gpb_start(state, world, info, goal, now) then
          return
        end
        -- Pre-flight tree check: PPT plans build wall_shields, each
        -- costs WALL_SHIELD_BUILD_COST trees. Better to gather BEFORE
        -- approaching — once at the standoff, the forest may be on the
        -- other side of the pill / a river / etc., and gathering then
        -- forces the tank to leave its hard-won standoff.
        local need_gather = false
        local trees_needed = 0
        local n_pots = 0
        -- CHARGE NOW: no tree gather.
        if goal._is_ppt and goal._shield_scan and goal._shield_scan.best
           and not goal._charge_now then
          local w = goal._shield_scan.best
          local pots = w.best_aim_idx and w.aims[w.best_aim_idx]
                       and w.aims[w.best_aim_idx].potential_blockers
          -- a planned pill drop (pt2_kind "pill") costs a pill's trees
          if pots and #pots > 0 then
            n_pots = #pots
            trees_needed = require("pt2_attack").plan_trees(pots)
            if (info.trees or 0) < trees_needed then
              need_gather = true
            end
          end
        end
        -- C.FARM_EN_ROUTE_ONLY: no stop for wood. The tank drives to its
        -- standoff now; builder.set_mode farms only trees ahead on the nav
        -- path whose trip meets the tank on the way (farm_en_route.lua).
        -- The standoff's tree check builds walls only with trees on hand.
        goal._fer_need = nil
        if need_gather and C.FARM_EN_ROUTE_ONLY then
          need_gather = false
          goal._fer_need = trees_needed
          print2(string.format("FARM_EN_ROUTE t=%d plan trees=%d/%d walls=%d -> drive (no gather_trees)",
                 now, info.trees or 0, trees_needed, n_pots))
        end
        if need_gather then
          goal.substate = "gather_trees"
          goal._trees_for_walls = trees_needed
          goal._gather_start    = now
          goal._gather_last_progress = now
          goal._gather_last_trees    = info.trees or 0
          print(string.format(TAG .. " ATTACK: plan_position -> gather_trees (%d/%d trees for %d walls)",
                info.trees or 0, trees_needed, n_pots))
        else
          local unsafe = armour_unsafe_for_pill_take(info, pill and pill.health, blitz_2plus, goal)
          if unsafe then
            clear_attack_goal(state, "abort@approach_entry — " .. unsafe)
            return
          end
          -- A person's attack order past HUMAN_ATTACK_BLITZ_WAIT_MAX_S does
          -- not wait for the accept any more: it approaches.
          if blitz_join_unaccepted(state, info) and not goal._hcap_over then
            -- Ally is blitzing this pill and we're not accepted yet — HOLD at
            -- plan_position (keep the standoff fresh, let squad negotiation run);
            -- don't approach uninvited. Flips to approach on accept, or re-plans
            -- when the call closes / we're rejected.
            if M.blitz_hold_expired(state, goal, now) then
              clear_attack_goal(state, "blitz hold: no invite")
              return
            end
            if BRAIN_DEBUG_MODE then print2(string.format("BLITZ_HOLD_PP t=%d pill=%s — ally blitz, awaiting accept; negotiate before approach", state.tick or 0, tostring(goal.target_id))) end
          else
            -- C.SETUP_NO_WATER: a setup leg that can never be used is
            -- rejected before the drive (setup_water.plan_reject).
            local _swr = C.SETUP_NO_WATER and SW.plan_reject(goal)
            if _swr then
              setup_water_replan(state, goal, pmx, pmy, now, "plan", _swr)
              return
            end
            goal.substate = "approach"
            print(string.format(TAG .. " ATTACK: plan_position -> approach, standoff=(%d,%d) precise=(%.1f,%.1f)",
                  goal.standoff_mx, goal.standoff_my,
                  goal.standoff_fx or goal.standoff_mx + 0.5,
                  goal.standoff_fy or goal.standoff_my + 0.5))
            print2(string.format("PP_TO_APPROACH standoff=(%d,%d) precise=(%.1f,%.1f) approach=(%.1f,%.1f) deg=%s pill=(%d,%d)",
                  goal.standoff_mx, goal.standoff_my,
                  goal.standoff_fx or goal.standoff_mx + 0.5,
                  goal.standoff_fy or goal.standoff_my + 0.5,
                  goal.approach_fx or -1, goal.approach_fy or -1,
                  tostring(goal._chosen_deg), goal.mx, goal.my))
          end
        end
      end
    end
    -- Fall through to draw
  end

  -- ══════════════════════════════════════════════════════════════════
  -- Substate-independent early GO — a commander still EN ROUTE to its standoff.
  -- The blitz_wait handler's early-GO only fires once the COMMANDER is parked,
  -- so a slow commander (planning / gathering trees / walking in) makes ready
  -- soldiers wait on it even when the squad already has the numbers. Here we
  -- check the whole SET's parked blitzers from ANY en-route substate: the
  -- commander isn't parked (contributes 0), so it takes SQUAD_BLITZ_GO_EARLY_READY
  -- SOLDIERS already in blitz_wait to trigger. On trigger we abandon the
  -- walls/PPT creep and rush in with them (overwhelm charge), broadcasting GO.
  if state.squad_role == "c" and goal._blitz and not goal._blitz_committed
     and BLITZ_EARLY_GO_ENROUTE_SUBS[goal.substate or ""] then
    local _wp = goal.target_id and world.pills and world.pills[goal.target_id] or nil
    if _wp and (_wp.health or 0) > 0 then
      local _t, _r, _mb, _un, _inwait = squad.blitz_ready_status(state, now, info.player_number or -1, info)
      -- Commander counts itself if it too is parked at a firing spot (any of the
      -- past-approach PPT substates: aim / in_range_* — blitz_wait is handled by
      -- its own branch, not this en-route path). Same BLITZ_READY_SUBS set the
      -- soldier tally uses, so the quorum is symmetric across the squad.
      local _self_parked = squad.BLITZ_READY_SUBS[goal.substate or ""] and 1 or 0
      local set_inwait = _self_parked + (_inwait or 0)
      if set_inwait >= squad.blitz_min() then
        local _prev = goal.substate
        goal._blitz_committed    = true
        goal._blitz_start_armour = info.armour or 0
        -- BLITZ_BLOCKER_PILL (review round 3, 2026-12-08): the same
        -- go_commit cancel as commit_fire (a clean log).
        if C.BLITZ_BLOCKER_PILL then
          require("blitz_blocker").on_commit(goal, info, now)
        end
        goal._blitz_party        = blitz_party_count(state, now, info.player_number or -1, goal.target_id)
        goal._blitz_party_tick   = now
        goal._is_ppt             = false        -- charge FAST like the soldiers, not PPT creep
        goal._charge_braking     = nil
        goal.substate            = "charge"
        goal._blitz_go           = true         -- broadcast GO (bgo) in init.lua
        state.squad_blitz_go     = true
        -- Quorum met -> this is a real GO, so top the party up to the blitz
        -- suicider minimum. Once per take (the goal field dies with the goal).
        if not goal._blitz_su_done then
          goal._blitz_su_done = true
          squad.blitz_designate_suiciders(state, info, now, goal.target_id)
        end
        -- ...and if an enemy tank is already sitting on the pill we're charging,
        -- the take is CONTESTED: everyone goes in as a suicider.
        blitz_contested_check(goal, state, world, info, now)
        print2(string.format("BLITZ_GO_ENROUTE t=%d set_inwait=%d (>=%d) [%s] %s from sub=%s -- soldiers parked, commander rushing in", now, set_inwait, squad.blitz_min(), squad.blitz_size_label(), squad.blitz_contested_label(goal._blitz_contested), tostring(_prev)))
        return
      end
    end
  end

  -- ══════════════════════════════════════════════════════════════════
  -- gather_trees: hold position before approach, let LGM harvest nearby
  -- forest until we have enough trees for the planned shield walls.
  -- The builder's existing "gather" mode (set via builder.set_mode) does
  -- the actual work — including all the smarts about reachable forest,
  -- LGM_DEPLOY_DIST cap, and danger-safe path. We just gate the
  -- transition to approach.
  -- ══════════════════════════════════════════════════════════════════
  if goal.substate == "gather_trees" then
    local trees_have = info.trees or 0
    local trees_need = goal._trees_for_walls or 0
    -- Track tree-count progress so we can detect "no nearby forest"
    -- via a no-progress timeout instead of waiting the full hard cap.
    if trees_have ~= goal._gather_last_trees then
      goal._gather_last_trees    = trees_have
      goal._gather_last_progress = now
    end
    local stalled = (now - (goal._gather_last_progress or now)) > 250  -- ~5 s
    -- A person's attack order also times out at HUMAN_ATTACK_GATHER_MAX_S.
    local timed_out = (now - (goal._gather_start or now)) > (C.PPT_GATHER_TIMEOUT or 1500)
                      or M.human_gather_cap_over(goal, state, now)
    -- CHARGE NOW, or an ally ready on the pill (ally_ready.lua): stop
    -- gathering and go.
    local ally_go = goal._is_ppt and require("ally_ready").ready(state, goal.target_id)
    if trees_have >= trees_need or goal._charge_now or ally_go then
      local unsafe = armour_unsafe_for_pill_take(info, pill and pill.health, blitz_2plus, goal)
      if unsafe then
        clear_attack_goal(state, "abort@approach_entry — " .. unsafe)
        return
      end
      if ally_go then require("ally_ready").gather_cut(goal, trees_have, trees_need) end
      goal.substate = "approach"
      goal._trees_for_walls = nil
      goal._gather_start    = nil
      goal._gather_last_progress = nil
      goal._gather_last_trees    = nil
      print(string.format(TAG .. " ATTACK: gather_trees -> approach (%d trees stocked)", trees_have))
    elseif stalled or timed_out then
      -- Demote out of PPT entirely so the rest of the attack runs the
      -- legacy non-PPT flow (charge -> engage -> swerve, near-edge aim
      -- via the per-tick fallback in init.lua). Wiping _shield_scan
      -- frees init.lua's aim override to set aim_mx/aim_my from the
      -- pill-edge geometry instead of the corner the scan picked,
      -- which would otherwise be unprotected without walls.
      local unsafe = armour_unsafe_for_pill_take(info, pill and pill.health, blitz_2plus, goal)
      if unsafe then
        clear_attack_goal(state, "abort@approach_entry — " .. unsafe)
        return
      end
      -- PT2_LOW_ARMOUR_COVER: no trees for the walls is no cover at low
      -- armour: no take without a shield, refuel instead.
      if C.PT2_LOW_ARMOUR_COVER and goal._is_ppt
         and require("pt2_attack").low_arm_cover(state, goal, info, pill, blitz_2plus) then
        clear_attack_goal(state, "abort@gather_trees — "
          .. require("pt2_attack").low_arm_fail(state, goal, info, pill, now, "trees"))
        return
      end
      goal.substate = "approach"
      goal._is_ppt = false
      goal._shield_scan = nil
      local why = stalled and "no nearby forest reachable" or "hard timeout"
      print(string.format(TAG .. " ATTACK: gather_trees -> approach (%s, %d/%d trees) — demoted to no-shield",
            why, trees_have, trees_need))
      goal._trees_for_walls = nil
      goal._gather_start    = nil
      goal._gather_last_progress = nil
      goal._gather_last_trees    = nil
    end
    -- Fall through to draw
  end

  -- The ally that ended the gathering is gone before the walls: gather again.
  if goal._ally_cut and require("ally_ready").regather(state, goal, info.trees or 0, now) then return end

  -- ── KILL_HARDLINE_RECHECK ─────────────────────────────────────────
  -- plan_position tests the kill_hardline gate once per goal. A tank
  -- that was out of HARDLINE_ENGAGE_RANGE then never rushes the 1-HP pill
  -- (Oil Rig, Nov 17: ~750 ticks around a 1-armour pill). With the knob on,
  -- the same gate is tested again each think in the pre-shoot substates
  -- (approach, aim, in_range_*); not build_walls / gather_trees / detree
  -- (the builder is at work) and not blitz_wait or swerve. A goal that
  -- fell back from kill_hardline (_charge_now_careful) never comes back.
  -- Before the standoff shot-path check: kill_hardline does not use the
  -- standoff line.
  local _khr_sub = goal.substate
  if C.KILL_HARDLINE_RECHECK and not goal._kill_rush and not goal._hardline_abort
     and pill and (pill.health or 0) == 1 and not goal._charge_now_careful
     and (_khr_sub == "approach" or _khr_sub == "aim" or _khr_sub == "in_range_position"
          or _khr_sub == "in_range_aim_pre" or _khr_sub == "in_range_aim"
          or _khr_sub == "in_range_aim_finetune") then
    local panger = pill.anger or 0
    local dist = U.rdist(bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8), pmx, pmy)
    local why = nil
    if info.armour < (C.ATTACK_RUSH_MIN_ARMOUR or 5) then why = "armour"
    elseif panger > (C.ATTACK_RUSH_MAX_ANGER or 0.34) then why = "anger"
    elseif squad.blitz_only(state) and not goal._blitz_committed then why = "blitz_only"
    elseif dist > (C.HARDLINE_ENGAGE_RANGE or 10) then why = "dist" end
    if not why then
      print2(string.format("KILL_HARDLINE_RECHECK t=%d pill=#%s (%d,%d) hp=1 armour=%d anger=%.2f dist=%d sub=%s",
        now, tostring(goal.target_id), pmx, pmy, info.armour, panger, dist, _khr_sub))
      goal._kill_rush_decided = true
      goal._kill_rush  = true
      goal._aim_locked = nil
      goal.substate    = "kill_hardline"
      if BRAIN_DEBUG_MODE then print(string.format(TAG .. " KILL-HARDLINE: pill@(%d,%d) hp=1 armour=%d anger=%.2f", pmx, pmy, info.armour, panger)) end
      return
    end
    if BRAIN_DEBUG_MODE and (not goal._khr_rej_t or now - goal._khr_rej_t >= 50) then
      goal._khr_rej_t = now
      print2(string.format("KILL_HARDLINE_RECHECK_NO t=%d pill=#%s (%d,%d) why=%s armour=%d anger=%.2f dist=%d sub=%s",
        now, tostring(goal.target_id), pmx, pmy, why, info.armour, panger, dist, _khr_sub))
    end
  end

  -- ── PT2_FINISH_NO_COVER_MAX_ANGER re-plan ─────────────────────────
  -- Pill take v2 driving: the take was planned before the 1-health pill
  -- cooled to the finish anger (or the pill or our armour changed since).
  -- Plan again, once per change (pt2_attack.finish_recheck). After the
  -- kill_hardline recheck, so a calm pill still goes to kill_hardline.
  if goal._is_ppt and C.PILLTAKE_V2_EVALUATOR
     and require("pt2_attack").finish_recheck(goal, info, pill, now, _khr_sub) then
    reset_to_plan_position(state, goal)
    return
  end

  -- ══════════════════════════════════════════════════════════════════
  -- Per-tick standoff shot-path sanity check.
  -- Runs for every pre-fire substate where the standoff is committed
  -- but the shot hasn't been taken yet.  Catches pills placed in the
  -- corridor (e.g. by build_pill_strategic racing with build_walls)
  -- and ≥2-wall pile-ups without waiting for LGM to return to tank.
  -- ══════════════════════════════════════════════════════════════════
  do
    local sub = goal.substate
    if pill and goal.standoff_fx and
       (sub == "approach"         or sub == "build_walls"       or
        sub == "aim"              or sub == "in_range_position"  or
        sub == "in_range_aim_pre" or sub == "in_range_aim"       or
        sub == "in_range_aim_finetune") then
      -- Rate-limit to once per ~0.5 s (25 ticks @ 50 Hz).
      goal._sanity_check_tick = goal._sanity_check_tick or 0
      local reason
      if now - goal._sanity_check_tick >= 25 then
        goal._sanity_check_tick = now
        reason = standoff_shot_obstacle(goal, pill, world)
      end
      if reason then
        -- Step 1 of the blocked-line ladder (loss_b6 bot3 t=9483): before giving
        -- up this spot, ask whether a DIFFERENT point on the same pill — another
        -- corner, or the centre — is shootable from the standoff we already
        -- picked. Same origin the sanity check itself uses (the planned spot, not
        -- the moving tank), so a "yes" is a line this spot can genuinely hold.
        local ladder = try_reaim(state, goal, world,
                                 math.floor(goal.standoff_fx * 256 + 0.5),
                                 math.floor(goal.standoff_fy * 256 + 0.5),
                                 pill.mx, pill.my, now, "SANITY", reason)
        if ladder ~= "blocked" then
          -- Re-aimed (or we searched a moment ago and are letting the gun catch
          -- up): the take carries on from the same spot, no replan at all.
          reason = nil
          if ladder == "ok" and
             (sub == "in_range_aim" or sub == "in_range_aim_pre" or
              sub == "in_range_aim_finetune") then
            -- The PPT aim substates latch _aim_locked / _pre_aim_locked against
            -- the OLD corner. Moving the aim without dropping those would let
            -- in_range_aim advance on a stale lock (and finetune keep tapping
            -- off a heading it verified for a line we just abandoned), so restart
            -- the aim leg on the new corner.
            goal.substate              = "in_range_aim"
            goal.aim_tick              = now
            goal._aim_locked           = nil
            goal._pre_aim_locked       = nil
            goal._finetune_taps        = 0
            goal._finetune_start       = nil
            goal._finetune_reached_tap = nil
            goal._finetune_path        = nil
            goal._finetune_on_pill     = nil
          end
        end
      end
      if reason then
        print(string.format(TAG ..
          " SANITY: shot path blocked (%s) in %s — replanning", reason, sub))
        print2(string.format("SANITY_REPLAN sub=%s reason=%s standoff=(%.1f,%.1f) pill=(%d,%d)",
          sub, reason, goal.standoff_fx or -1, goal.standoff_fy or -1, goal.mx, goal.my))
        -- Step 2. A PILL in the line does not move: replanning to the same angle
        -- just loops (20260831_092854 bot2: four SANITY_REPLANs on pill 6 at
        -- (127,139), same standoff every time, then a blocker dropped beside
        -- it and the LGM stranded). Ban the chosen angle bucket and its two
        -- neighbours on this pill -- same mechanism as the approach timeout,
        -- which the spot scan honours -- so the next plan_position picks a
        -- line the pill is not in. Give the take up only after
        -- SANITY_PILL_REPLANS_MAX different SPOTS have failed with no clear aim
        -- on any of them.
        if reason:sub(1, 7) == "pill at" then
          -- Ladder step 1 already ran above and found NO clear aim from this
          -- standoff. Tag it the way the three firing sites tag theirs, so
          -- "the ladder ran" is one greppable shape across all four.
          print2(string.format("SANITY_BLOCKED t=%d pill=(%d,%d) obstacle=%s standoff=(%.1f,%.1f) sub=%s -> replan",
            now, pill.mx, pill.my, reason,
            goal.standoff_fx or -1, goal.standoff_fy or -1, sub))
          local abandon, bucket, tries =
            blocked_line_replan(state, goal, pill.mx, pill.my, now)
          if bucket then
            print2(string.format("SANITY_BAN t=%d pill=(%d,%d) angles=%d..%d (%s) replans=%d",
              now, pill.mx, pill.my, (bucket - 5) % 360, (bucket + 5) % 360, reason,
              tries))
          end
          if abandon then
            print2(string.format("SANITY_ABANDON t=%d pill=(%d,%d) after %d friendly-pill shot-path replans; off the pool until t=%d",
              now, pill.mx, pill.my, tries, now + (C.PP_BLACKLIST_TICKS or 500)))
            clear_attack_goal(state, "shot path blocked by our own pill on every tried angle")
            return
          end
        else
          -- 2+ walls on the line: never counted as a spot tried and never
          -- abandons the take (unchanged) — just replan.
          reset_to_plan_position(state, goal)
        end
      end
    end
  end

  -- PT2_DBL_STANDOFF_CLEAR_SHOT, arrival part (pt2_dbl.so_check): a double
  -- take's plan aim (goal._pt2.dblso, set by pt2_attack.finish) is shot
  -- again in the aim substates, once each time the tank enters a new
  -- square (the map may have changed since the plan). The shot is from
  -- the standoff point the tank fires from (dso.so_x, so_y: the nudged
  -- point after PT2_DBL_NUDGE) and its square, never from the tank's
  -- square: the "aim" substate runs at the run-up point, up to 1.5 squares
  -- behind the standoff (Dec 21 2026 bug, refit_dblso on5: the shot from
  -- run-up square (147,132) hit base (143,126) and banned a good point).
  -- With DBL_TAKE_MIN_LANE_BRAD / DBL_TAKE_WHOLE_STEP_AIM the lane and
  -- whole gun steps are tested from the same float point. No clear shot
  -- at A: ban the plan's standoff point for A (PT2_DBL_SO_POS_BAN; knob
  -- off: the plan's angle on A) and plan again.
  do
    local dso = goal._pt2 and goal._pt2.dblso
    local sub = goal.substate
    if dso and C.PT2_DBL_STANDOFF_CLEAR_SHOT and pill and dso.so_x and dso.so_y
       and pill.mx == dso.A.mx and pill.my == dso.A.my
       and (sub == "aim" or sub == "in_range_aim_pre" or sub == "in_range_aim"
            or sub == "in_range_aim_finetune") then
      local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
      local sq = tmy * 256 + tmx
      if dso.checked_sq ~= sq then
        dso.checked_sq = sq
        local PD = require("pt2_dbl")
        local smx, smy = math.floor(dso.so_x), math.floor(dso.so_y)
        local ok, by, bx, bby = PD.so_check(world, pill, smx, smy, dso.aim, now, "arrive",
                                            pill, dso.so_x, dso.so_y, dso.aim_idx,
                                            { ox = math.floor(dso.so_x * 256 + 0.5),
                                              oy = math.floor(dso.so_y * 256 + 0.5) })
        if not ok then
          PD.so_reject(state, world, pill, dso.so_x, dso.so_y, dso.deg, goal.target_id, now,
                       dso.goal_pill, by, bx, bby)
          reset_to_plan_position(state, goal)
          return
        end
      end
    end
  end

  -- ══════════════════════════════════════════════════════════════════
  -- kill_hardline: nav to a tile beside the pill and fire on every clear
  -- shot until it's dead. Steering (attack_pill_steer) owns the navigation,
  -- neighbour-tile selection, and firing; this block only handles the two
  -- terminal conditions — pill dead, or steering signalled it can't reach
  -- any tile beside the pill (goal._hardline_abort).
  -- ══════════════════════════════════════════════════════════════════
  if goal.substate == "kill_hardline" then
    if goal._hardline_abort then
      -- CHARGE NOW: no tile beside the pill.  Do not drop the goal (the
      -- same pill would be picked again and the charge would restart, over
      -- and over); take the careful charge-now way from plan_position
      -- (standoff, aim, fire, no waits, no new blockers).  orders.lua does
      -- not restart a human-shooting charge on this pill for a while.
      if goal._charge_now then
        print2(string.format("CHARGE_NOW_CAREFUL t=%d pill=#%s why=%s",
          now, tostring(goal.target_id), tostring(goal._hardline_abort)))
        state._charge_now_abort = { tid = goal.target_id, t = now }
        goal._charge_now_careful = true
        goal._kill_rush, goal._kill_rush_decided = nil, nil
        goal._hardline_abort, goal._hardline_bad = nil, nil
        goal._hardline_mx, goal._hardline_my = nil, nil
        reset_to_plan_position(state, goal)
        return
      end
      clear_attack_goal(state, "kill_hardline abort: " .. tostring(goal._hardline_abort))
      return
    end
    if not pill or (pill.health or 0) <= 0 then
      clear_attack_goal(state, "kill_hardline: pill dead")
      return
    end
    -- nothing else to do — steering drives + fires; fall through to draw
  end

  -- ══════════════════════════════════════════════════════════════════
  -- approach: navigate to standoff position, brake to stop
  -- ══════════════════════════════════════════════════════════════════
  -- ══════════════════════════════════════════════════════════════════
  -- blitz_wait: in position at our engage spot. Hold (issue no drive
  -- command so the tank stays put) and run the squad GO handshake.
  --   * soldier — reports rdy=1 (broadcast in init.lua) and watches the
  --     commander's GO key (bgo). On GO → commit and charge.
  --   * commander — waits until every live squad soldier is in blitz_wait
  --     (rdy=1), or the SQUAD_BLITZ_READY_TIMEOUT elapses, then broadcasts GO
  --     and charges.
  -- Pre-commit commander-death abort is handled at the top of update().
  -- ══════════════════════════════════════════════════════════════════
  if goal.substate == "blitz_wait" then
    state.squad_blitz_in_position = true
    -- C.BLITZ_COVER_ONLY_AT_STANDOFF (Andrew 2026-12-08 (delegated decision,
    -- review)): note the first tick of this blitz_wait stay. Fire from cover
    -- at GO needs a stay that began before the GO tick.
    if C.BLITZ_BLOCKER_PILL and C.BLITZ_COVER_ONLY_AT_STANDOFF then
      require("blitz_blocker").note_wait(goal, now)
    end
    -- "Aimed" gate for our readiness report: we only tell the commander we're
    -- ready (rdy=1, broadcast in init.lua) once we're not just in position but
    -- actually FACING the pill within SQUAD_BLITZ_AIM_TOL brad. The blitz_wait
    -- hold turns us onto the pill over a few ticks; until that converges we hold
    -- back rdy, so on GO every soldier can fire/charge immediately rather than
    -- burning the strike window spinning to face the target.
    do
      -- Measure against the aim we will actually fire down (centre or the corner
      -- the spot scan picked), so readiness agrees with where the gun is turning.
      local _atx = goal.aim_wx and (goal.aim_wx / 256.0) or (pmx + 0.5)
      local _aty = goal.aim_wy and (goal.aim_wy / 256.0) or (pmy + 0.5)
      local _ad = U.aim_at_f(info.tankx / 256.0, info.tanky / 256.0, _atx, _aty)
      state.squad_blitz_aimed = math.abs(U.adiff(U.gun_angle(info), _ad)) <= (C.SQUAD_BLITZ_AIM_TOL or 8)
    end

    -- Target pill gone (someone else killed it / it died) → nothing to GO for.
    -- Abort for a clean re-pick. Applies to commander AND soldier.
    local _wp = goal.target_id and world.pills and world.pills[goal.target_id] or nil
    if not (_wp and (_wp.health or 0) > 0) then
      clear_attack_goal(state, "blitz_wait: target pill gone")
      return
    end

    -- C.BLITZ_BLOCKER_PILL (Andrew, 2026-12-07): a carried pill becomes a
    -- blocker pill, timed to the last member (blitz_blocker.lua).
    if C.BLITZ_BLOCKER_PILL then
      require("blitz_blocker").update(state, world, info, goal, pmx, pmy, now)
    end

    -- Commit to firing on GO. If we BUILT a shield (goal._blitz_shielded — only a
    -- no-joiner full-pill blitz does) AND we're still effectively solo, fire from
    -- BEHIND it via the normal aim → in_range PPT path; it must NOT charge into its
    -- own walls. Every other case charges in — INCLUDING a true 2+ tank blitz
    -- (blitz_2plus): with an ally rushing we overwhelm together instead of the
    -- commander hanging back threading its shield while the soldier charges alone.
    local function commit_fire()
      -- ── GO gate: never commit to a charge line we cannot shoot down. ──
      -- 20260831_173448 bot2 t6150: solo blitz on pill #4 at (124,139), we GO'd
      -- from (133,141) with our OWN pill #6 sitting at (126,139) dead on the
      -- line. The charge's per-tick shot-path check caught it one tick later
      -- (CHARGE_ABORT_OBSTACLE) and binned the whole take. Check it HERE, before
      -- we enter charge, with the SAME simulation the charge aborts on, so we
      -- never target a line we can't hit.
      --   * Only the charging branch needs this. The shielded/PPT branch below
      --     fires from behind its walls and threads its own corner aim.
      --   * We test the aim the PLANNER chose (goal.aim_wx/aim_wy — pill centre
      --     or the corner the spot scan proved shootable from this spot), not
      --     the pill centre, because that is the line the charge now steers
      --     down. Falls back to the centre when no aim was planned.
      --   * Still re-checked at the GO moment against the LIVE world: an ally
      --     can drop a pill into the corridor long after our standoff was
      --     chosen, so screening at spot-selection time alone is not enough.
      --     The scan hard-rejects blocked spots now, so this should fire rarely
      --     instead of looping (20260831_222819 bot2: 467 blocked GOs).
      -- A wall on the line is fine (shells clear it) — only the impassable set
      -- shot_path_obstacle_count returns math.huge for (a live deployed pill)
      -- stops us.
      if not (goal._blitz_shielded and goal._shield_scan) then
        local aim_wx = goal.aim_wx or bit.bor((bit.lshift(pmx, 8)), 128)
        local aim_wy = goal.aim_wy or bit.bor((bit.lshift(pmy, 8)), 128)
        -- Where the test shell starts. A soldier is NOT parked at its standoff
        -- here: it waits at its SETUP point, ATTACK_APPROACH_OFFSET (2.25 tiles)
        -- further out along the same ray, and fires only after the charge has
        -- carried it in to the standoff. KEEL tested from the live tank (the
        -- SETUP point), a different line from the one the charge fires down
        -- (20260924_224514 bot0: SETUP (127.52,146.37) missed our pill #15 by
        -- 0.01 tile, the standoff line ran into it). With
        -- C.BLITZ_GO_GATE_FROM_STANDOFF the soldier tests from its planned
        -- standoff float point instead. The commander keeps the live position.
        local gox, goy = blitz_go_origin(info, goal)
        local go_obs, go_why = shot_path_obstacle_count(info, goal, world, aim_wx, aim_wy, gox, goy)
        if go_obs == math.huge then
          -- Step 1 of the blocked-line ladder: a blocked CENTRE (or blocked
          -- planned corner) says nothing about the pill's other three corners.
          -- Try them from the same origin before touching the plan (loss_b6
          -- bot3 t=9483 is the charge-side twin of this: a neighbouring pill
          -- clipped one aim line and binned the take).
          local ladder = try_reaim(state, goal, world, gox, goy,
                                   pmx, pmy, now, "BLITZ_GO", go_why)
          if ladder ~= "blocked" then
            -- Re-aimed on the spot (or holding while the gun swings onto the new
            -- corner): GO stands, fall through and commit.
            go_obs = 0
          end
        end
        -- Blitz LOS margin (C.BLITZ_SPOT_LOS_MARGIN > 0): the line must also
        -- keep its tapering distance from walls / pills / bases. Re-aims onto
        -- another aim point that passes both tests; nil when none does.
        -- BLITZ_BLOCKER_PILL: blitz_go_margin leaves our own built blocker
        -- square out of the test (review round 2, 2026-12-08).
        if go_obs ~= math.huge and goal._blitz then
          local mwhy = blitz_go_margin(state, goal, world, gox, goy, pmx, pmy, now)
          if mwhy then go_obs, go_why = math.huge, mwhy end
        end
        if go_obs == math.huge then
          -- Step 2. Ban this approach angle the way SANITY_BAN does — the
          -- blocker is a pill, it will not move, so replanning on the same line
          -- just loops — and go back to plan_position on the SAME pill for a
          -- fresh SPOT.
          -- Escalate like SANITY_ABANDON. A friendly pill sitting between us and
          -- the target blocks every line from this side, and plan_position kept
          -- re-picking the same eastern spot every 10 ticks (loss_b2 bot2: 467
          -- BLITZ_GO_BLOCKED on pill (128,139), ally pill at (130,139), ~90 s
          -- burned). After SANITY_PILL_REPLANS_MAX SPOTS with no clear aim on
          -- any of them, give the take up and blacklist the pill for a while.
          -- The counter is _sanity_pill_replans, shared with the standoff sanity
          -- check and the two firing substates: one "spots tried" number for the
          -- whole take rather than one per site.
          local abandon, bucket, tries =
            blocked_line_replan(state, goal, pmx, pmy, now)
          if abandon then
            print2(string.format("BLITZ_GO_ABANDON t=%d pill=(%d,%d) after %d blocked spots (obstacle=%s) -> blacklist",
              now, pmx, pmy, tries, tostring(go_why)))
            clear_attack_goal(state, "blitz GO blocked by a friendly pill on every tried line")
            return
          end
          print2(string.format("BLITZ_GO_BLOCKED t=%d pill=(%d,%d) obstacle=%s tank=(%d,%d) origin=(%.2f,%.2f) banned=%s spots=%d -> replan",
            now, pmx, pmy, tostring(go_why),
            bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8), gox / 256.0, goy / 256.0,
            bucket and string.format("%d..%d", (bucket - 5) % 360, (bucket + 5) % 360) or "none",
            tries))
          return
        end
      end
      goal._blitz_committed    = true
      goal._blitz_start_armour = info.armour or 0  -- baseline for damage-gated swerve
      -- BLITZ_BLOCKER_PILL (review round 2, 2026-12-08): at GO, a blocker
      -- whose build order has not gone out (plan, start) is cancelled.
      if C.BLITZ_BLOCKER_PILL then
        require("blitz_blocker").on_commit(goal, info, now)
      end
      goal._blitz_party        = blitz_party_count(state, now, info.player_number or -1, goal.target_id)
      goal._blitz_party_tick   = now
      if goal._blitz_shielded and goal._shield_scan then
        goal.substate = "aim"
        goal.aim_tick = now
        goal._aim_locked = nil
        if blitz_2plus then
          -- Ally is here and rushing. Broadcast GO RIGHT AWAY — we no longer make
          -- the ally wait for us to be in position. But we STILL thread the full
          -- PPT in_range procedure to the EXACT engage spot behind the shield:
          -- firing from off-spot risks our own shots clipping the blockers. Only
          -- the wait is dropped, not the precise positioning.
          goal._blitz_go = true
          state.squad_blitz_go = true
        end
        -- Solo shielded (no ally): GO stays DEFERRED to shoot_pill entry (see the
        -- shoot_pill handler). A shielded PPT commander spends many ticks threading
        -- aim → in_range_aim_pre → in_range_aim → shoot_pill before it can fire;
        -- broadcasting GO now would send a lone late soldier charging in long
        -- before we're actually shooting from behind the shield to support it.
      elseif C.BLITZ_BLOCKER_PILL and goal._bbk
             and require("blitz_blocker").fire_from_cover(goal, world, now) then
        -- BLITZ_BLOCKER_PILL (2026-12-07, Andrew): our blocker pill is up.
        -- Fire from cover at our standoff behind it, no charge.
      else
        -- Overwhelm charge: no shield to thread around, so charge FAST like the
        -- soldiers. Clear _is_ppt — otherwise steering's charge uses the slow PPT
        -- creep (PPT_CHARGE_MAX_SPEED) meant for landing precisely behind a wall,
        -- and the commander crawls in while the soldiers rush (saw it stall:
        -- 20260604_165828 bot0 t3734).
        goal._is_ppt = false
        goal._charge_braking = nil
        goal.substate = "charge"
        goal._blitz_go = true   -- charge is immediate → GO now so we all rush together
      end
    end

    -- CHARGE NOW (attack ping): no wait for the handshake.  A commander sends
    -- GO so its soldiers go in with it; a soldier goes without the GO.
    if goal._charge_now then
      if state.squad_role == "c" then state.squad_blitz_go = true end
      commit_fire()
      print2(string.format("BLITZ_GO_CHARGE_NOW t=%d pill=#%s role=%s -> %s",
        now, tostring(goal.target_id), tostring(state.squad_role), goal.substate))
      return
    end

    -- Pill softened below the blitz threshold while we waited: a coordinated
    -- overwhelm is overkill for a near-dead pill, so stop waiting for the GO
    -- handshake and just finish it (solo). commit_fire broadcasts GO so any
    -- joiner stops waiting too. Only pre-fire (commit_fire latches it).
    -- Blitz-only (squad.blitz_only): no "finish it solo" -- keep waiting for GO.
    if _wp and (_wp.health or 0) > 0 and (_wp.health or 0) < (C.HARD_TAKE_MIN_HP or 12)
       and not squad.blitz_only(state) then
      goal._blitz = false
      goal._blitz_solo = true
      state.squad_blitz_go = true
      commit_fire()
      print2(string.format("BLITZ_ABANDON t=%d pill=#%d hp=%d < %d — finishing solo from blitz_wait",
            now, goal.target_id or -1, _wp.health or 0, C.HARD_TAKE_MIN_HP or 12))
      return
    end

    -- Already committed and back here? Then the blocked-line ladder sent us from
    -- charge / shoot_pill / the GO gate to plan_position, we re-approached, and
    -- the in-position decision routed us into blitz_wait a second time. GO is
    -- already out — the soldiers are charging — so do NOT run the handshake
    -- again and make everyone wait on a commander who has already said go.
    -- Re-run the fire gate straight away from the new standoff.
    if goal._blitz_committed then
      print2(string.format("BLITZ_RECOMMIT t=%d pill=(%d,%d) spot=(%s,%s) — GO already sent, skipping blitz_wait",
        now, pmx, pmy, tostring(goal.standoff_mx), tostring(goal.standoff_my)))
      commit_fire()
      return
    end

    if state.squad_role == "c" then
      local total, ready, min_bd, any_unseen, inwait = squad.blitz_ready_status(state, now, info.player_number or -1, info)
      -- Blitz-only (squad.blitz_only): nobody answering is NOT a solo GO. Fall
      -- through to the wait below: a joiner can still arrive. At READY_TIMEOUT
      -- with party=1 < MIN: without BLITZ_ONLY_EXTEND_WAIT the take is given
      -- up (BLITZ_ABANDON_SHORT); with it the wait is extended up to
      -- BLITZ_ONLY_EXTEND_MAX times first, then given up the same way
      -- (2026-09-26: before the cap it extended forever).
      -- HUMAN_NEAR_BLITZ_CAP: a human team-mate within
      -- ORDER_HUMAN_NEAR_SUICIDE_TILES (goal._human_near) and no soldier at
      -- all: go now, blitz-only or not.
      local _hn_solo = C.HUMAN_NEAR_BLITZ_CAP and goal._human_near and total == 0
      if total == 0 and (not squad.blitz_only(state) or _hn_solo) then
        -- Nobody (left) answering. If we SKIPPED walls for a joiner who is now
        -- gone (full-pill PPT, no shield built), degrade to a normal SOLO
        -- PROTECTED take: re-approach so the in-position decision builds the
        -- shield (no joiner now → it won't skip). Otherwise (shield already up,
        -- or a soft pill) just GO solo immediately — nobody to wait for.
        if goal._is_ppt and not goal._blitz_shielded then
          goal._blitz             = false
          goal._blitz_solo        = true
          goal._blitz_committed   = nil
          goal._blitz_ready_since = nil
          state.squad_blitz_engage_mx, state.squad_blitz_engage_my = nil, nil
          state.squad_blitz_engage_fx, state.squad_blitz_engage_fy = nil, nil
          state.squad_blitz_engage_deg  = nil
          state.squad_blitz_bd          = nil
          state.squad_blitz_in_position = nil
          goal.substate = "approach"
          print2(string.format("BLITZ t=%d pill=%s -- joiner gone, degrade to solo PPT (build walls)", now, tostring(goal.target_id)))
          return
        end
        state.squad_blitz_go = true
        commit_fire()
        print2(string.format("BLITZ_GO t=%d SOLO (total=0) -> %s", now, goal.substate))
        return
      end
      if not goal._blitz_ready_since then
        goal._blitz_ready_since   = now
        goal._blitz_prog_tick     = now      -- last progress check
        goal._blitz_prog_bd       = min_bd   -- closest pending soldier's walk dist then
        goal._blitz_timeout_ext   = 0        -- accumulated patience extension
      end
      -- Progress-based patience: every PROGRESS_CHECK ticks, if the closest
      -- still-approaching soldier got CLOSER to its standoff (min bd dropped),
      -- grant another PROGRESS_CHECK ticks. A soldier still closing in keeps the
      -- commander waiting; one that stalls (no bd drop) stops extending, so the
      -- base READY_TIMEOUT still fires and we don't wait on a stuck tank forever.
      -- min_bd is measured from the soldier's LIVE position whenever we can see
      -- its tank (every tick, exact); for an out-of-sight soldier we fall back to
      -- its broadcast bd, which only refreshes coarsely — so as the deadline
      -- nears we directly QUERY any unseen soldier (bwq) for a fresh position and
      -- grant one more window if the answer shows it's still closing.
      local CHK = C.SQUAD_BLITZ_PROGRESS_CHECK or 100
      if (now - (goal._blitz_prog_tick or now)) >= CHK then
        if min_bd and goal._blitz_prog_bd and min_bd < goal._blitz_prog_bd then
          goal._blitz_timeout_ext = (goal._blitz_timeout_ext or 0) + CHK
        end
        goal._blitz_prog_bd   = min_bd
        goal._blitz_prog_tick = now
      end
      -- Final-window "where are you?" query for unseen pending soldiers.
      local eff       = (C.SQUAD_BLITZ_READY_TIMEOUT or 150) + (goal._blitz_timeout_ext or 0)
      local remaining = eff - (now - goal._blitz_ready_since)
      local LEAD      = C.SQUAD_BLITZ_QUERY_LEAD or 50
      local querying  = false
      if any_unseen and remaining > 0 and remaining <= LEAD then
        querying = true
        -- (Re)latch the broadcast through the window so the soldier sees it; reset
        -- the one-shot extension gate each fresh window.
        if not state._blitz_query_until or now > state._blitz_query_until then
          state._blitz_query_pid    = goal.target_id
          state._blitz_query_until  = now + LEAD
          goal._blitz_query_checked = false
          print2(string.format("BLITZ_WHERE_Q t=%d pill=%s rem=%d -- querying unseen soldier(s)", now, tostring(goal.target_id), remaining))
        end
        -- One extension per query if the (freshly answered) min_bd shows progress.
        if not goal._blitz_query_checked and min_bd and goal._blitz_prog_bd
           and min_bd < goal._blitz_prog_bd then
          goal._blitz_timeout_ext   = (goal._blitz_timeout_ext or 0) + CHK
          goal._blitz_prog_bd       = min_bd
          goal._blitz_query_checked = true
          print2(string.format("BLITZ_WHERE_A t=%d pill=%s min_bd=%s -- still closing, +%d", now, tostring(goal.target_id), tostring(min_bd), CHK))
        end
      else
        state._blitz_query_pid = nil   -- not in the window → stop asking
      end
      eff = (C.SQUAD_BLITZ_READY_TIMEOUT or 150) + (goal._blitz_timeout_ext or 0)
      local timed_out = (now - goal._blitz_ready_since) >= eff
      if BRAIN_DEBUG_MODE then state._blitz_wait_viz = { tick = now, pill = goal.target_id, total = total, ready = ready, min_bd = min_bd, ready_since = goal._blitz_ready_since, ext = goal._blitz_timeout_ext or 0, eff_timeout = eff, prog_bd = goal._blitz_prog_bd, base_timeout = (C.SQUAD_BLITZ_READY_TIMEOUT or 150), timed_out = timed_out, unseen = any_unseen, querying = querying, blitz_min = squad.blitz_min(), blitz_max = squad.blitz_max(), blitz_src = squad.blitz_size_source, contested = goal._blitz_contested } end
      -- Heartbeat: why are we still waiting? (print is a no-op in the brain, so
      -- the GO decision was previously invisible in print2 logs.)
      if BRAIN_DEBUG_MODE and (now % 25 == 0) then print2(string.format("BLITZ_WAIT_CMD t=%d total=%d ready=%d party=%d/%d min_bd=%s ext=%d timed_out=%s wait_age=%d is_ppt=%s shielded=%s [%s]", now, total, ready, 1 + (total or 0), squad.blitz_min(), tostring(min_bd), goal._blitz_timeout_ext or 0, tostring(timed_out), now - (goal._blitz_ready_since or now), tostring(goal._is_ppt), tostring(goal._blitz_shielded), squad.blitz_size_label())) end
      -- Early GO on critical mass: once ENOUGH of the SET (commander + all
      -- soldiers) are PARKED at their standoffs (sub=blitz_wait), fire GO now
      -- instead of waiting for stragglers or the timeout. We're in blitz_wait
      -- here, so the commander counts itself (+1); inwait is the soldiers parked
      -- at their spots. The threshold is the per-bot party MIN (squad.blitz_min,
      -- default 2 = commander + 1 parked soldier already goes); a
      -- still-approaching extra joins on the broadcast GO. (Mirrors the
      -- substate-independent pre-dispatch check that lets a commander still en
      -- route GO when 2 soldiers are already waiting on it.)
      local bmin       = squad.blitz_min()
      -- The party MIN is a floor on: the commander plus every soldier that has
      -- COMMITTED to this take (total). Committed, not ready — at the timeout
      -- the stragglers are by definition not ready yet, and requiring MIN READY
      -- there would make the timeout unusable. At the default MIN of 2 this is
      -- always satisfied (the total==0 case returned above), so nothing changes
      -- unless a "blitz=" token raised it.
      local party      = 1 + (total or 0)
      local set_inwait = 1 + (inwait or 0)
      local early_go = set_inwait >= bmin
      -- Blitz-only hold (C.BLITZ_ONLY_EXTEND_WAIT, 2026-09-25, Andrew): with no
      -- soloers allowed and a party MIN set, the only GO is the PARKED set
      -- (commander + soldiers at their spots in a ready substate = set_inwait)
      -- reaching MIN. Committed-but-still-driving soldiers do not count, and
      -- the timeout neither charges nor abandons: it adds one more
      -- SQUAD_BLITZ_READY_TIMEOUT to the wait. The call stays open in
      -- blitz_wait, so recruiting goes on meanwhile. At most
      -- BLITZ_ONLY_EXTEND_MAX extensions (2026-09-26), then the take is given
      -- up below (BLITZ_ABANDON_SHORT).
      local bo_hold = squad.blitz_only(state) and C.BLITZ_ONLY_EXTEND_WAIT
      if BRAIN_DEBUG_MODE and state._blitz_wait_viz then
        local v = state._blitz_wait_viz
        v.parked = set_inwait
        v.bo_hold = bo_hold
        v.bo_ext_n = goal._blitz_only_ext_n or 0
      end
      local verdict = M.blitz_cmdr_go_verdict(bo_hold, timed_out, ready, total, party, set_inwait, bmin,
                                              goal._blitz_only_ext_n or 0, C.BLITZ_ONLY_EXTEND_MAX or 3)
      -- HUMAN_NEAR_BLITZ_CAP: with a human team-mate near (goal._human_near)
      -- the commander waits at most HUMAN_ATTACK_BLITZ_WAIT_MAX_S at its spot.
      if verdict ~= "go" and C.HUMAN_NEAR_BLITZ_CAP and goal._human_near
         and (C.HUMAN_ATTACK_BLITZ_WAIT_MAX_S or 0) > 0
         and (now - goal._blitz_ready_since) >= C.HUMAN_ATTACK_BLITZ_WAIT_MAX_S * 50 then
        print2(string.format("BLITZ_GO_HUMAN_NEAR t=%d pill=%s verdict=%s waited=%d ready=%d/%d parked=%d -- human near, GO",
          now, tostring(goal.target_id), verdict, now - goal._blitz_ready_since, ready, total, set_inwait))
        verdict = "go"
      end
      -- A person's attack order past HUMAN_ATTACK_BLITZ_WAIT_MAX_S: GO now,
      -- whoever is parked. No more waiting, no blitz-only extension, and no
      -- short-handed abandon of the take the person asked for.
      if goal._hcap_over and verdict ~= "go" then
        print2(string.format("BLITZ_GO_HUMAN_CAP t=%d pill=%s verdict=%s ready=%d/%d party=%d parked=%d min=%d -- person's order, GO",
          now, tostring(goal.target_id), verdict, ready, total, party, set_inwait, bmin))
        verdict = "go"
      end
      if verdict == "extend" then
        local add = C.SQUAD_BLITZ_READY_TIMEOUT or 150
        goal._blitz_timeout_ext = (goal._blitz_timeout_ext or 0) + add
        goal._blitz_only_ext_n  = (goal._blitz_only_ext_n or 0) + 1
        print2(string.format("BLITZ_WAIT_EXTEND t=%d pill=%s parked=%d < min=%d, extensions=%d/%d (+%d, wait now %d) ready=%d/%d party=%d [%s %s] -- blitz-only: no GO short",
          now, tostring(goal.target_id), set_inwait, bmin, goal._blitz_only_ext_n, C.BLITZ_ONLY_EXTEND_MAX or 3, add,
          (C.SQUAD_BLITZ_READY_TIMEOUT or 150) + goal._blitz_timeout_ext,
          ready, total, party, squad.blitz_size_label(), squad.blitz_only_label(state)))
        if BRAIN_DEBUG_MODE and state._blitz_wait_viz then
          state._blitz_wait_viz.bo_ext_n = goal._blitz_only_ext_n
          state._blitz_wait_viz.ext = goal._blitz_timeout_ext
          state._blitz_wait_viz.eff_timeout = (C.SQUAD_BLITZ_READY_TIMEOUT or 150) + goal._blitz_timeout_ext
          state._blitz_wait_viz.timed_out = false
        end
        return
      end
      -- Short-handed at the deadline: MIN is HARD, so do NOT charge with fewer
      -- tanks than the blitz asks for. Give up the take instead — clearing the
      -- attack goal also drops our blitz standoff/claim state, which closes the
      -- open call (init.lua broadcasts bcc on the transition) and frees any
      -- soldier still holding for a GO that is never coming. The next replan
      -- picks a fresh goal; if this pill still looks worth a blitz the call
      -- reopens, which is also the recruiting window a third tank needs.
      -- Blitz-only with the extensions used up (BLITZ_ONLY_EXTEND_MAX) ends
      -- here too, with party possibly >= min but parked < min.
      if verdict == "abandon" then
        print2(string.format("BLITZ_ABANDON_SHORT t=%d pill=%s party=%d parked=%d min=%d (ready=%d/%d inwait=%d ext=%d) [%s] -- READY_TIMEOUT with too few tanks; releasing the call instead of charging short",
              now, tostring(goal.target_id), party, set_inwait, bmin, ready, total, inwait or 0, goal._blitz_only_ext_n or 0, squad.blitz_size_label()))
        clear_attack_goal(state, string.format("blitz_wait: READY_TIMEOUT short-handed (party=%d parked=%d < min=%d, ext=%d)", party, set_inwait, bmin, goal._blitz_only_ext_n or 0))
        return
      end
      -- C.BLITZ_BLOCKER_PILL (Andrew, 2026-12-07): hold GO while a member's
      -- blocker pill is planned or building, up to
      -- BLITZ_BLOCKER_TIMEOUT_TICKS; then GO as today.
      if verdict == "go" and C.BLITZ_BLOCKER_PILL
         and require("blitz_blocker").go_hold(state, world, info, goal, pmx, pmy, now) then
        return
      end
      if verdict == "go" then
        state.squad_blitz_go = true        -- broadcast GO (bgo) in init.lua
        -- Same moment the quorum is met (NOT the short-handed abandon above):
        -- designate random soldiers until the blitz has BLITZ_MIN_SUICIDERS
        -- suiciders. Once per take.
        if not goal._blitz_su_done then
          goal._blitz_su_done = true
          squad.blitz_designate_suiciders(state, info, now, goal.target_id)
        end
        -- ...and if an enemy tank is already sitting on the pill we're charging,
        -- the take is CONTESTED: everyone goes in as a suicider.
        blitz_contested_check(goal, state, world, info, now)
        commit_fire()
        print2(string.format("BLITZ_GO t=%d ready=%d/%d party=%d/%d set_inwait=%d timed_out=%s early=%s [%s] %s -> %s", now, ready, total, party, bmin, set_inwait, tostring(timed_out), tostring(early_go), squad.blitz_size_label(), squad.blitz_contested_label(goal._blitz_contested), goal.substate))
      end
      return
    else
      -- Soldier: hold for the commander's GO, but never freeze forever. Abort if
      -- the commander is no longer a live leader of THIS take:
      --   * its tank died (tank_dead_at, fast),
      --   * it retargeted / dropped attack_pill, or went silent/disconnected
      --     (slot inactive at ally-expiry), checked via its broadcast,
      --   * or the hard SQUAD_BLITZ_WAIT_TIMEOUT backstop elapses (commander
      --     silently stuck). The squad layer clears our commitment on the same
      --     signals (tripping the top-of-update abort); this is the in-state
      --     guarantee we don't stand frozen.
      local cmdr  = state.squad_cmdr
      local cslot = cmdr and ally_state.get(cmdr) or nil
      if not M.blitz_cmdr_on_take(state, goal.target_id) then
        clear_attack_goal(state, "blitz_wait: commander gone/retargeted/dead")
        return
      end
      if not goal._blitz_wait_since then
        goal._blitz_wait_since = now
        goal._blitz_wait_entry = now   -- first blitz_wait tick (the follow log reads it)
      end
      -- C.BLITZ_SOLDIER_WAIT_FOLLOW_CMDR: under blitz-only the commander
      -- extends its own wait (BLITZ_WAIT_EXTEND, at most BLITZ_ONLY_EXTEND_MAX
      -- times, then it clears its goal and sends bcc). While it still
      -- has the call open on our pill and names us in bac, restart our
      -- backstop from its last message, so we do not time out under a
      -- commander that is still waiting for the set. Silent / call closed /
      -- dropped us = no restart, and the backstop runs from there.
      if M.blitz_soldier_wait_follow(state, goal, cslot, cmdr, info.player_number or -1, now) then
        goal._blitz_wait_since = cslot.last_tick
      end
      if (now - goal._blitz_wait_since) > (C.SQUAD_BLITZ_WAIT_TIMEOUT or 1500) then
        clear_attack_goal(state, "blitz_wait: GO never arrived (timeout)")
        return
      end
      local go = ally_state.get_key(cmdr, "bgo")
      -- Missed-GO fallback: bgo is a one-shot broadcast (and a shielded/PPT
      -- commander only sends it at shoot_pill entry), so it's easy to miss. If we
      -- never saw it but the commander's OWN broadcast shows it's already FIRING
      -- on our pill (shoot_pill / charge / engage / swerve), the GO happened and
      -- we missed it — commit now instead of waiting out SQUAD_BLITZ_WAIT_TIMEOUT.
      -- (aim / in_range_* are pre-fire — bgo isn't sent yet — so we keep holding.)
      if go ~= "1" then
        local csub = cslot.info.sub
        if csub == "shoot_pill" or csub == "charge" or csub == "engage" or csub == "swerve" then
          go = "1"
          print2(string.format("BLITZ_GO_MISSED t=%d cmdr=%s sub=%s -> infer GO", now, tostring(cmdr), tostring(csub)))
        end
      end
      -- HUMAN_NEAR_BLITZ_CAP: the same cap for a soldier with a human
      -- team-mate near.
      if go ~= "1" and C.HUMAN_NEAR_BLITZ_CAP and goal._human_near
         and (C.HUMAN_ATTACK_BLITZ_WAIT_MAX_S or 0) > 0
         and (now - goal._blitz_wait_since) >= C.HUMAN_ATTACK_BLITZ_WAIT_MAX_S * 50 then
        go = "1"
        print2(string.format("BLITZ_GO_HUMAN_NEAR t=%d cmdr=%s -- human near, soldier goes without GO", now, tostring(cmdr)))
      end
      -- A person's attack order past HUMAN_ATTACK_BLITZ_WAIT_MAX_S: do not
      -- wait for the commander's GO any more; go in now.
      if go ~= "1" and goal._hcap_over then
        go = "1"
        print2(string.format("BLITZ_GO_HUMAN_CAP t=%d cmdr=%s -- person's order, soldier goes without GO", now, tostring(cmdr)))
      end
      if go == "1" then
        commit_fire()
        print2(string.format("BLITZ_GO_RX t=%d from cmdr=%s -> %s", now, tostring(cmdr), goal.substate))
      end
      return
    end
  end

  if goal.substate == "approach" then
    -- C.BLITZ_BLOCKER_PILL (Andrew, 2026-12-07): plan and time a blocker pill
    -- while we drive in (blitz_blocker.lua; it returns at once off a blitz).
    if C.BLITZ_BLOCKER_PILL then
      require("blitz_blocker").update(state, world, info, goal, pmx, pmy, now)
    end
    -- Armour minimums are re-enforced EVERY tick on approach, not just at join /
    -- build-walls entry: if we take fire on the way in and drop below the floor,
    -- ABORT the take instead of diving in weak.
    --   * Carrying a pillbox is cautious mode: CARRY_APPROACH_MIN_ARMOUR_ONE
    --     with one pill, CARRY_APPROACH_MIN_ARMOUR_MANY with more (KEEL/MAST:
    --     SQUAD_COMMANDER_MIN_ARMOUR, 30); don't risk the pills we're holding.
    --   * The pill-HP-relative unsafe floor (armour_unsafe_for_pill_take) still
    --     exempts a 2+ tank blitz, where the partner shares the incoming fire.
    --   * CHARGE NOW IGNORES SAFETY waives both floors.
    local _carried = info.carried_pills or 0
    local _carry_floor = (_carried >= 2)
      and (C.CARRY_APPROACH_MIN_ARMOUR_MANY or C.SQUAD_COMMANDER_MIN_ARMOUR or 30)
      or  (C.CARRY_APPROACH_MIN_ARMOUR_ONE or C.SQUAD_COMMANDER_MIN_ARMOUR or 30)
    if _carried >= 1
       and (info.armour or 0) < _carry_floor
       and not goal._order_person
       and not (goal._charge_now and C.CHARGE_NOW_IGNORE_SAFETY) then
      clear_attack_goal(state, string.format("approach abort: carrying %d pill(s), armour %d < %d",
        _carried, info.armour or 0, _carry_floor))
      return
    end
    local _appr_unsafe = armour_unsafe_for_pill_take(info, pill and pill.health, blitz_2plus, goal)
    if _appr_unsafe then
      clear_attack_goal(state, "approach abort: " .. _appr_unsafe)
      return
    end
    -- C.BLITZ_SOLDIER_JOIN_CHARGE: the commander charged (bgo seen, or its own
    -- broadcast shows a firing substate) while this soldier is still driving
    -- to its setup point.
    --   * At least as close to the pill (Euclidean, tank to pill centre) as
    --     its setup point is: join the charge now.  blitz_wait's soldier
    --     branch sees the GO on the same think and commits (commit_fire).
    --   * Further out: drop the goal, so goal selection picks whatever fits.
    --     state._blitz_charge_missed remembers the pill.  When goal selection
    --     hands the SAME pill back while that charge still runs (a person's
    --     order on the pill, or the blitz row again), the new goal joins the
    --     charge at once instead of dropping again: no loop, and no wait at
    --     a setup point the charge has already left behind.
    if C.BLITZ_SOLDIER_JOIN_CHARGE and goal._blitz and not goal._blitz_committed
       and state.squad_role == "s" and state.squad_cmdr then
      local cslot = ally_state.get(state.squad_cmdr)
      local ci = cslot and cslot.active and cslot.info
      if ci and ci.goal == "attack_pill" and tonumber(ci.target or "") == goal.target_id then
        local csub = ci.sub
        local charged = ally_state.get_key(state.squad_cmdr, "bgo") == "1"
          or csub == "charge" or csub == "shoot_pill" or csub == "engage"
          or csub == "swerve"
        if charged then
          local pcx, pcy = pmx + 0.5, pmy + 0.5
          local sx = goal.approach_fx or goal.standoff_fx
          local sy = goal.approach_fy or goal.standoff_fy
          local dt = math.sqrt((info.tankx / 256.0 - pcx) ^ 2 + (info.tanky / 256.0 - pcy) ^ 2)
          local ds = sx and sy and math.sqrt((sx - pcx) ^ 2 + (sy - pcy) ^ 2) or nil
          local miss = state._blitz_charge_missed
          local rejoin = miss and miss.tid == goal.target_id
                         and now - miss.tick <= (C.SQUAD_BLITZ_WAIT_TIMEOUT or 1500)
          if rejoin or (ds and dt <= ds) then
            print2(string.format("BLITZ_JOIN_CHARGE t=%d pill=#%s cmdr=%s csub=%s dist=%.2f setup=%s%s -> blitz_wait (GO)",
              now, tostring(goal.target_id), tostring(state.squad_cmdr), tostring(csub), dt,
              ds and string.format("%.2f", ds) or "nil", rejoin and " rejoin" or ""))
            state._blitz_charge_missed = nil
            goal.substate = "blitz_wait"
            state.squad_blitz_in_position = true
            return
          elseif ds then
            print2(string.format("BLITZ_CHARGE_MISSED t=%d pill=#%s cmdr=%s csub=%s dist=%.2f > setup=%.2f -> drop goal",
              now, tostring(goal.target_id), tostring(state.squad_cmdr), tostring(csub), dt, ds))
            state._blitz_charge_missed = { tid = goal.target_id, tick = now }
            clear_attack_goal(state, "blitz soldier too far when the commander charged")
            return
          end
        end
      end
    end
    local _t_app0 = BRAIN_PROFILE and clock_us() or 0
    if not goal.standoff_mx then
      goal.substate = "plan_position"
      goal.scan_spots = nil
      goal._shield_scan = nil
      goal._shield_scan_pending = nil
      goal._plan_show_tick = nil
      goal._plan_logged = nil
      print(TAG .. " ATTACK: approach has no standoff, replanning")
    else
      -- First-tick init for approach progress timer (used for the
      -- timeout below). Reset on every entry from another substate.
      if not goal._approach_start then
        goal._approach_start = now
        goal._approach_last_progress = now
        goal._approach_last_dist = nil
        if C.APPROACH_AVOID_BLOCKED_TILE then goal._approach_nudges = nil end
        -- PT2_FAST_SETUP: a v2 take that qualifies drives to the fast
        -- setup point S instead (fast_setup.lua approach_for_goal).
        if C.PT2_FAST_SETUP and goal._is_ppt and goal._pt2 then
          require("fast_setup").approach_for_goal(state, goal, info, world, now,
                                                  shot_path_obstacle_count)
          if fs_body_fit_replan(state, goal, pmx, pmy, now) then return end
        end
      end
      -- C.APPROACH_SKIP_RUNUP_ON_LANE (approach_skip.lua): the tank already
      -- on the firing lane at the standoff does not drive a circle back to
      -- the run-up point behind it.
      require("approach_skip").check(goal, info, world, now, shot_path_obstacle_count, state)

      -- Reach the approach point (precise float, 1.5 tiles behind standoff).
      -- Tolerance: 64 wu (1/4 tile) AND speed <= 4.
      if not goal.approach_fx and not goal.approach_mx then
        -- Recover: compute approach point from standoff on the fly.
        print2(string.format("APPROACH_RECOVER no setup point, computing from standoff=(%s,%s) pill=(%d,%d) deg=%s",
          tostring(goal.standoff_mx), tostring(goal.standoff_my), pmx, pmy, tostring(goal._chosen_deg)))
        if goal.standoff_mx then
          local sfx = goal.standoff_fx or (goal.standoff_mx + 0.5)
          local sfy = goal.standoff_fy or (goal.standoff_my + 0.5)
          local dx = sfx - (pmx + 0.5)
          local dy = sfy - (pmy + 0.5)
          local d = math.sqrt(dx * dx + dy * dy)
          if d > 0.01 then
            local ux, uy = dx / d, dy / d
            goal.approach_fx = sfx + ux * C.ATTACK_APPROACH_OFFSET
            goal.approach_fy = sfy + uy * C.ATTACK_APPROACH_OFFSET
            goal.approach_mx = U.mclamp(math.floor(goal.approach_fx))
            goal.approach_my = U.mclamp(math.floor(goal.approach_fy))
          else
            goal.approach_fx = sfx
            goal.approach_fy = sfy
            goal.approach_mx = goal.standoff_mx
            goal.approach_my = goal.standoff_my
          end
        else
          goal.substate = "plan_position"
          goal.scan_spots = nil
          goal._plan_show_tick = nil
          goal._plan_logged = nil
          return
        end
      end
      -- C.APPROACH_AVOID_BLOCKED_TILE (approach_nudge.lua): a setup point on
      -- a square a tank cannot enter (a pill of any owner, a wall, deep sea,
      -- a hostile base) moves to the nearest point on the same travel line
      -- or the same ring. Log line APPROACH_NUDGE.
      if C.APPROACH_AVOID_BLOCKED_TILE then
        require("approach_nudge").check(goal, info, world, now, pmx, pmy)
      end
      -- C.SETUP_NO_WATER (setup_water.land_setup): a tank with no boat never
      -- drives into the river to reach a setup point there. Every source of
      -- the setup point reaches this step, so one check covers them all.
      if C.SETUP_NO_WATER then
        SW.land_setup(goal, info, world, now, "setup")
      end
      local afx = goal.approach_fx or (goal.approach_mx + 0.5)
      local afy = goal.approach_fy or (goal.approach_my + 0.5)
      local awx = math.floor(afx * 256 + 0.5)
      local awy = math.floor(afy * 256 + 0.5)
      local adist = U.wdist(info.tankx, info.tanky, awx, awy)
      -- Approach-spot marker: the point this substate drives to (the same
      -- approach_fx/fy that APPROACH_TICK logs), a line on to the standoff
      -- and a line on to the pill. Cyan so it is not confused with
      -- kill_lgm_engage's magenta "APPROACH" ring, which marks a kill_lgm
      -- option and not this goal.
      if BRAIN_DEBUG_MODE and viz.is_on("attack_pill_approach") then
        local R, G, B = 0, 210, 255
        viz.circle("attack_pill_approach", afx, afy, 0.45, R, G, B, 240)
        viz.circle("attack_pill_approach", afx, afy, 0.10, R, G, B, 255)
        viz.text("attack_pill_approach", afx, afy + 0.6,
                 string.format("PILL APPROACH (%d,%d)", math.floor(afx), math.floor(afy)),
                 "center", R, G, B, 255, 0.4)
        if goal._runup_skip then
          viz.text("attack_pill_approach", afx, afy + 1.0,
                   goal._runup_skip == "past"
                     and "RUN-UP SKIPPED: on lane, fire from here (APPROACH_SKIP_RUNUP_ON_LANE)"
                     or  "RUN-UP SKIPPED: on lane, creep to standoff (APPROACH_SKIP_RUNUP_ON_LANE)",
                   "center", R, G, B, 255, 0.35)
        end
        local sfx = goal.standoff_fx or (goal.standoff_mx and goal.standoff_mx + 0.5)
        local sfy = goal.standoff_fy or (goal.standoff_my and goal.standoff_my + 0.5)
        if sfx and sfy then
          viz.line("attack_pill_approach", afx, afy, sfx, sfy, R, G, B, 200)
          viz.line("attack_pill_approach", sfx, sfy, pmx + 0.5, pmy + 0.5, R, G, B, 140)
        end
      end
      if now % 25 == 0 then
        print2(string.format("APPROACH_TICK t=%d adist=%.0f tank=(%d,%d) approach_wu=(%d,%d) standoff=(%.1f,%.1f) last_prog=%d last_dist=%s",
          now, adist, info.tankx, info.tanky, awx, awy,
          goal.standoff_fx or -1, goal.standoff_fy or -1,
          goal._approach_last_progress or -1, tostring(goal._approach_last_dist)))
      end
      -- Closing the distance counts as progress and resets the timer.
      if goal._approach_last_dist == nil or adist < goal._approach_last_dist - 4 then
        goal._approach_last_progress = now
        goal._approach_last_dist     = adist
      end

      -- Stall give-up: if we make no progress closing the gap for
      -- ~10s (most often an ally is parked in our approach path),
      -- abandon the attack_pill goal entirely. pick_goal picks a new
      -- target next tick — could be the same pill from a different
      -- angle, or something else. Cheaper than waiting on a contested
      -- approach. Mirrors APPROACH_GIVE_UP_TICKS in spirit but skips
      -- the angle-ban / plan_position transition; we want a fresh
      -- goal selection at the top, not a same-pill retry.
      local APPROACH_STALL_GIVE_UP_TICKS = 500
      -- C.SETUP_NO_WATER: a tank with no boat stalled on a river square short
      -- of the setup point (approach_nudge.STALL_TICKS with no progress, so
      -- before the steering stuck detector) gets the setup logic, not
      -- STUCK_RECOVERY / escape_water: a river setup point moves to land,
      -- else this angle is banned and the take plans again. The river drains
      -- shells, so the tank never waits there.
      if C.SETUP_NO_WATER and not info.inboat
         and (now - goal._approach_last_progress) >= require("approach_nudge").STALL_TICKS then
        local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
        if U.ttype(tmx, tmy) == C.T_RIVER then
          if not SW.land_setup(goal, info, world, now, "stall") then
            goal._sw_shore = true
            setup_water_replan(state, goal, pmx, pmy, now, "stall",
              string.format("river_stall_(%d,%d)", tmx, tmy))
          end
          return
        end
      end
      if (now - goal._approach_last_progress) > APPROACH_STALL_GIVE_UP_TICKS then
        print(string.format(TAG ..
          " ATTACK: approach stalled (no progress in %d ticks, dist=%.0f) — abandoning attack_pill",
          APPROACH_STALL_GIVE_UP_TICKS, adist))
        print2(string.format("APPROACH_ABANDON dist=%.0f stall=%d pill=(%d,%d)",
          adist, APPROACH_STALL_GIVE_UP_TICKS, pmx, pmy))
        clear_attack_goal(state, "approach stalled")
        return
      end
      -- Generous spot tolerance: 1/2 tile (128 wu). We don't need to land
      -- exactly on the approach point — close + stopped + facing the pill is
      -- enough to start the take. (Was 16 wu / 1/16 tile, which forced a slow
      -- creep right onto the spot.)
      local DIST_TOL  = 128
      -- Speed gate stays tight so we actually stop before engaging. Matches the
      -- creep target speed in steering.lua; insisting on 0 hangs the substate.
      local SPEED_TOL = 4
      -- Facing gate: the tank must be pointed at the pill so the take can
      -- aim/fire immediately instead of pivoting from a bad heading. ~10° — wide
      -- enough that the hard-hold turn in steering doesn't oscillate past it.
      local FACE_TOL  = 7   -- brad (256 = full circle), ~9.8 deg
      local pill_dir  = U.aim_at_f(info.tankx / 256.0, info.tanky / 256.0,
                                   pmx + 0.5, pmy + 0.5)
      local face_corr = U.adiff(U.gun_angle(info), pill_dir)
      local facing_ok = math.abs(face_corr) <= FACE_TOL

      -- HUD overlay near the tank: current distance + threshold so we
      -- can see live what's blocking the transition.
      if BRAIN_DEBUG_MODE and viz.is_on("approach_dist") then
        local twx = info.tankx / 256.0
        local twy = info.tanky / 256.0
        local dist_ok  = adist <= DIST_TOL
        local speed_ok = info.speed <= SPEED_TOL
        local dr, dg, db = dist_ok  and 100 or 255, dist_ok  and 255 or 100, 100
        local sr, sg, sb = speed_ok and 100 or 255, speed_ok and 255 or 100, 100
        viz.text("approach_dist", twx + 1.0, twy - 1.0,
          string.format("dist=%.0f/%d", adist, DIST_TOL),
          "topleft", dr, dg, db, 255)
        viz.text("approach_dist", twx + 1.0, twy - 0.4,
          string.format("spd=%.0f/%d", info.speed, SPEED_TOL),
          "topleft", sr, sg, sb, 255)
        local fr, fg, fb = facing_ok and 100 or 255, facing_ok and 255 or 100, 100
        viz.text("approach_dist", twx + 1.0, twy + 0.2,
          string.format("face=%.0f/%d", math.abs(face_corr), FACE_TOL),
          "topleft", fr, fg, fb, 255)
      end

      -- C.SETUP_NO_WATER: parked at the setup point. River squares on the
      -- leg to the standoff are roaded first (the builder, builder.lua
      -- setup_road); the tank waits here at most SETUP_ROAD_WAIT_TICKS.
      -- This runs on distance + stopped, before the facing test: a tank that
      -- turns slowly (in river, g45 brain 86300) must not miss it
      -- (refit_riversetup_g45).
      if C.SETUP_NO_WATER and adist <= DIST_TOL and info.speed <= SPEED_TOL then
        local _swv, _swwhy = SW.arrival(state, world, info, goal, now)
        if _swv == "hold" then
          goal._approach_last_progress = now
          return
        elseif _swv == "reject" then
          setup_water_replan(state, goal, pmx, pmy, now, "arrival", _swwhy)
          return
        end
      end
      if adist <= DIST_TOL and facing_ok and
         effectively_stopped(state, info, now, SPEED_TOL, 5, "approach") then
        -- Blitz routing at the setup point:
        --   * a JOINER already answered (>=1 squadmate), OR it's a non-PPT take —
        --     SKIP walls and rally now (blitz_wait → GO). The simultaneous
        --     overwhelm is the protection, so on GO EVERYONE charges (the
        --     commander too: no shield was built → goal._blitz_shielded stays nil).
        --   * full-pill PPT with NOBODY joined yet — fall through and build the
        --     shield FIRST. The call stays JOINABLE through build_walls; a soldier
        --     who joins mid-build just makes us finish the walls then rally
        --     (build_walls -> blitz_wait, goal._blitz_shielded set). After a shield
        --     IS built the commander fires the usual PPT route, never charges.
        if goal._blitz then
          -- Pill already softened below the blitz threshold by the time we got
          -- in position: skip the coordinated blitz_wait entirely and finish it
          -- solo (fall through to the normal in-position decision below). A
          -- near-dead pill doesn't warrant a multi-tank overwhelm / GO handshake.
          local _wp  = world.pills and world.pills[goal.target_id]
          local _php = _wp and _wp.health or 0
          -- Blitz-only (squad.blitz_only): no solo shortcut -- blitz it anyway.
          if _php > 0 and _php < (C.HARD_TAKE_MIN_HP or 12)
             and not squad.blitz_only(state) then
            goal._blitz = false
            goal._blitz_solo = true
            print2(string.format("BLITZ_ABANDON t=%d pill=#%d hp=%d < %d — finishing solo (skip blitz_wait)",
                  now, goal.target_id or -1, _php, C.HARD_TAKE_MIN_HP or 12))
            -- C.BLITZ_PILL_BLOCKER_ONLY: a soldier that finishes the pill
            -- solo still builds no walls (only the commander does).
            if C.BLITZ_PILL_BLOCKER_ONLY and not goal._blitz_cmdr and state.squad_cmdr ~= nil then
              goal._pbo_soldier_solo = true
              print2(string.format("BLITZ_ABANDON_SOLDIER t=%d pill=#%d -> no walls pill_blocker_only",
                    now, goal.target_id or -1))
            end
          else
            local _joined = squad.blitz_ready_status(state, now, info.player_number or -1)
            -- C.BLITZ_PILL_BLOCKER_ONLY (Andrew 2026-12-19): only the
            -- commander builds wall blockers; a soldier of a 2+ blitz skips
            -- the wall shield. _joined counts only the soldiers that joined
            -- US, so a soldier always read 0 here and built one (hvm22 g27 p1).
            local _pbo = C.BLITZ_PILL_BLOCKER_ONLY and blitz_2plus and not goal._blitz_cmdr
                         and state.squad_cmdr ~= nil and _joined == 0 and goal._is_ppt
            if _joined > 0 or not goal._is_ppt or _pbo then
              goal.substate = "blitz_wait"
              goal._blitz_ready_since = nil
              goal._approach_start = nil
              goal._approach_last_progress = nil
              goal._approach_last_dist = nil
              state.squad_blitz_in_position = true
              print2(string.format("BLITZ_INPOS t=%d joined=%d _is_ppt=%s -> blitz_wait (skip walls)%s",
                    now, _joined, tostring(goal._is_ppt), _pbo and " pill_blocker_only" or ""))
              return
            end
            -- full-pill PPT, no joiner yet → fall through to build the shield
          end
        end
        -- Shield-scan-driven wall building: prefer the explicit winner;
        -- if there's no winner, fall back to the standoff candidate so
        -- we can still build out its protection slots if any exist.
        local target_for_build = nil
        local why_no_build = "no shield scan"
        if goal._shield_scan then
          target_for_build = goal._shield_scan.best or goal._shield_scan.standoff
          if not goal._shield_scan.best then why_no_build = "no winner; using standoff" end
        end
        local pots = nil
        if target_for_build then
          if target_for_build.best_aim_idx and target_for_build.aims[target_for_build.best_aim_idx] then
            pots = target_for_build.aims[target_for_build.best_aim_idx].potential_blockers
            -- Lock the gun aim onto the chosen corner/center for the
            -- shield target. If best_aim_idx is set, that means at least
            -- one outgoing aim is clean, and that's the lane we want
            -- charge/aim/engage to all use. (Done unconditionally here
            -- in case the standoff itself ends up being target_for_build
            -- — the original best-only path doesn't set aim_mx/my then.)
            local off = shield.fire_aim(target_for_build.best_aim_idx)
            goal.aim_mx = pmx + off[1]
            goal.aim_my = pmy + off[2]
            -- Same aim in world units, for the GO gate / steering / sanity check.
            goal.aim_wx  = bit.lshift(pmx, 8) + math.floor(off[1] * 256)
            goal.aim_wy  = bit.lshift(pmy, 8) + math.floor(off[2] * 256)
            goal.aim_idx = target_for_build.best_aim_idx
          else
            why_no_build = "target has no clean aim (all blocked by wall)"
            -- No clean shot through any aim means PPT can't function
            -- (in_range_aim/shoot_pill rely on a chosen corner). Demote
            -- to non-PPT so aim transitions to the regular charge path
            -- instead of in_range_position, which would just sit idle.
            if goal._is_ppt then
              print(TAG .. " ATTACK: demoting shielded -> no-shield (no clean aim available)")
              goal._is_ppt = false
            end
          end
        end
        -- Tree budget check: each wall needs WALL_SHIELD_BUILD_COST
        -- trees. The pre-flight gather_trees substate (entered before
        -- approach in plan_position) should have stocked us by now —
        -- if we're still short here, gathering would either be wasted
        -- (no nearby forest reachable from the standoff) or undoing
        -- the approach we just finished. Degrade to no-shield aim.
        local needs_build = pots and #pots > 0
        -- Wall-building is a PPT-only behavior. If the per-tick health
        -- check has demoted us to non-PPT (pill HP < threshold), the
        -- whole point of shielded charge is moot — slot straight into
        -- the legacy charge path instead of detouring through a build.
        if needs_build and not goal._is_ppt then
          needs_build = false
          why_no_build = "no-shield (pill HP below threshold) — no walls needed"
        end
        -- A HUMAN TEAM-MATE WHO ARRIVED AFTER THE PLAN. plan_position makes
        -- the _is_ppt call once for the life of the goal, so a person who
        -- drove up while the bot was approaching would otherwise still watch
        -- it stop and build. The distance is re-read here, at the one place
        -- the walls are actually committed to, so the rule holds whenever the
        -- human turns up. ORDER_HUMAN_NEAR_SUICIDE_TILES = 0 turns it off.
        if needs_build and (C.ORDER_HUMAN_NEAR_SUICIDE_TILES or 0) > 0 then
          local hn = U.human_ally_near(info, bit.rshift(info.tankx or 0, 8),
                                       bit.rshift(info.tanky or 0, 8),
                                       C.ORDER_HUMAN_NEAR_SUICIDE_TILES)
          if hn then goal._human_near = hn end
          if hn and C.HUMAN_NEAR_WALL_SKIP then
            needs_build = false
            goal._is_ppt = false
            why_no_build = string.format("human ally %d away — going straight in", hn)
          end
        end
        -- An ally decoys this pill (C.HUMAN_DECOY_NO_BLOCKERS), re-read here
        -- so a decoy flag that came after the plan counts too.
        needs_build, why_no_build = M.hd_wall_commit(state, goal, needs_build,
                                                     why_no_build, pots and #pots or 0)
        -- CHARGE NOW: no more blockers.
        if needs_build and goal._charge_now then
          needs_build = false
          why_no_build = "charge now (attack ping) - no more blockers"
        end
        -- C.ALLY_READY_SKIP_WALLS: an ally is ready on the pill: no walls,
        -- engage. The approach timers end as they do below.
        if needs_build and require("ally_ready").go(state, goal, world, now, "approach") then
          goal._approach_start = nil
          goal._approach_last_progress = nil
          goal._approach_last_dist = nil
          return
        end
        -- C.BLITZ_PILL_BLOCKER_ONLY: a blitz soldier finishing solo
        -- (BLITZ_ABANDON) builds no walls; only the commander does.
        if needs_build and goal._pbo_soldier_solo then
          needs_build = false
          why_no_build = "blitz soldier finishing solo - only the commander builds walls"
        end
        -- a planned pill drop (pt2_kind "pill") costs a pill's trees
        local trees_needed = needs_build and require("pt2_attack").plan_trees(pots) or 0
        if needs_build and (info.trees or 0) < trees_needed then
          needs_build = false
          why_no_build = string.format("not enough trees (%d/%d for %d walls) at standoff",
                                       info.trees or 0, trees_needed, #pots)
        end
        -- Full-pill PPT blitz that has NO buildable wall slots: nothing to build,
        -- so rally now (blitz_wait → GO) instead of falling into the solo firing
        -- path. (A non-blitz take falls straight through to the normal decision.)
        if goal._blitz and not needs_build then
          goal.substate = "blitz_wait"
          goal._blitz_ready_since = nil
          state.squad_blitz_in_position = true
          return
        end
        local decision_msg
        if needs_build then
          local unsafe = armour_unsafe_for_pill_take(info, pill and pill.health, blitz_2plus, goal)
          if unsafe then
            clear_attack_goal(state, "abort@build_walls_entry — " .. unsafe)
            return
          end
          goal.substate = "build_walls"
          -- Reset the per-wall + global stall timers EVERY entry into
          -- build_walls so a re-entry (build_walls → aim → ... →
          -- build_walls again on the same goal) doesn't inherit stale
          -- timer state. Without this the per-wall stall check at the
          -- top of build_walls compares against a >5s-old _wall_idx_started
          -- on tick 1 and instantly skips the slot before the LGM can
          -- move. Lazy-init only runs when _wall_build_list is nil, so
          -- it can't be the sole reset point.
          goal._wall_build_last_progress  = now
          goal._wall_build_start          = now
          goal._wall_idx_started          = nil
          goal._wall_idx_prev_tt          = nil
          goal._wall_build_prev_man       = nil
          goal._wall_build_prev_idx       = nil
          decision_msg = string.format("BUILD_WALLS: %d slots (%s, score=%d, trees=%d/%d)",
                                       #pots, target_for_build.kind or "?",
                                       target_for_build.score or 0,
                                       info.trees or 0, trees_needed)
        else
          -- PT2_DBL_NEED_BLOCKER (Andrew 2026-12-18): no build (e.g. too few
          -- trees) and a double take with no blocker standing: abort as at
          -- the end of build_walls. A person's near or decoy take keeps its
          -- own rule (no blockers by design).
          if goal._is_ppt and not M.hd_no_blockers(state, goal)
             and require("pt2_attack").dbl_no_blocker(goal, world, now, "skip_build_walls",
                                                      "abort: ban angle, plan again", state, info) then
            local abandon, bucket, tries = blocked_line_replan(state, goal, pmx, pmy, now)
            print2(string.format("PT2_DBL_NO_BLOCKER_REPLAN t=%d ban=%s replans=%d why_no_build=%s -> %s",
              now, tostring(bucket), tries, tostring(why_no_build), abandon and "give up" or "plan again"))
            if abandon then
              clear_attack_goal(state, "pill take v2: double take with no blocker")
            end
            return
          end
          goal.substate = "aim"
          goal.aim_tick = now
          goal._aim_locked = nil
          if pots and #pots == 0 then why_no_build = "0 potential blockers (already all built or no slots exist)" end
          decision_msg = "skip build_walls: " .. why_no_build
        end
        -- Approach finished — clear its timer so a future re-entry
        -- starts a fresh countdown.
        goal._approach_start = nil
        goal._approach_last_progress = nil
        goal._approach_last_dist = nil
        print(TAG .. " ATTACK: at approach " .. decision_msg)
        -- Park the message on screen for ~2 seconds (100 ticks @ 50Hz)
        -- so the human can read it without scrubbing the trace.
        goal._build_decision_msg   = decision_msg
        goal._build_decision_until = now + 100
      else
        -- Hard approach timeout: if we make NO net progress closing
        -- the gap to the approach point in APPROACH_GIVE_UP_TICKS
        -- (~10 s @ 50 Hz), bail back to plan_position. Without this,
        -- the stuck-detection whitelist for "approach" can leave the
        -- tank parked indefinitely against an obstacle.
        local APPROACH_GIVE_UP_TICKS = 500
        goal._approach_timeout_total = APPROACH_GIVE_UP_TICKS
        if (now - goal._approach_last_progress) > APPROACH_GIVE_UP_TICKS then
          -- Ban this approach angle on this pill for 3 minutes (9000
          -- ticks @ 50Hz). evaluate_pill_difficulty's per-degree scan
          -- will skip banned buckets so plan_position's next pass picks
          -- a different angle. Bucket to 5° so close-but-not-identical
          -- candidate angles around the failed one are also excluded.
          if goal._chosen_deg then
            local pkey = pmy * 256 + pmx
            local pill_bans = state.banned_pill_angles[pkey]
            if not pill_bans then
              pill_bans = {}
              state.banned_pill_angles[pkey] = pill_bans
            end
            local bucket = math.floor((goal._chosen_deg % 360) / 5) * 5
            pill_bans[bucket] = now + 9000
            print(string.format(TAG .. " ATTACK: banning approach angle %d° on pill (%d,%d) for 3 min",
                  bucket, pmx, pmy))
          end
          print(string.format(TAG .. " ATTACK: approach stalled (no progress in %d ticks, dist=%d), replanning",
                APPROACH_GIVE_UP_TICKS, adist))
          print2(string.format("APPROACH_TIMEOUT dist=%d timeout=%d pill=(%d,%d) deg=%s",
            adist, APPROACH_GIVE_UP_TICKS, pmx, pmy, tostring(goal._chosen_deg)))
          goal.substate = "plan_position"
          goal.scan_spots = nil
          goal._shield_scan = nil
          goal._plan_show_tick = nil
          goal._plan_logged = nil
          goal._approach_start = nil
          goal._approach_last_progress = nil
          goal._approach_last_dist = nil
        end
      end
    end
    -- Fall through to draw
    if BRAIN_PROFILE_LOG then
      local _t_app1 = clock_us()
      if _t_app1 - _t_app0 > 300 then
        opt.append("optimize.log", string.format(
          "  [app] SLOW total=%.3f ms", (_t_app1 - _t_app0) / 1000))
      end
    end
  end

  -- ══════════════════════════════════════════════════════════════════
  -- build_walls: tank waits at approach point while LGM builds the
  -- shield walls along the chosen aim's protection slots, closest-to-
  -- pill first so the LGM never has to walk past a freshly built wall
  -- to reach the next site. Sets goal.wall_shield + goal.wall_mx/my
  -- one wall at a time; builder.lua picks them up via the wall_shield
  -- mode (which already knows how to dispatch BUILDMODE_BUILD).
  -- ══════════════════════════════════════════════════════════════════
  if goal.substate == "build_walls" then
    commit_soak_finish(goal, state, info)   -- one-time soak/swerve decision (PPT commit point)
    -- Early blitz on join (flag-gated): we only entered build_walls because we
    -- were a full-pill PPT with NOBODY joined at the in-position checkpoint. Keep
    -- building while joiners are still APPROACHING — the half-built shield is our
    -- protection until enough tanks actually arrive. Only once at least
    -- BLITZ_MIN_READY_TO_CHARGE blitzers are IN POSITION AND READY (rdy=1) does
    -- the simultaneous overwhelm replace the shield: abandon the remaining blocks
    -- and rally NOW. The commander itself always counts as 1 (it's at its
    -- standoff), so _ready ready soldiers means (_ready + 1) ready blitzers; a
    -- still-approaching tank beyond the threshold keeps closing and joins on GO.
    -- Mirror the in-position skip-walls route: blitz_wait WITHOUT _blitz_shielded,
    -- so on GO everyone (commander included) charges rather than firing from cover.
    -- C.BLITZ_PILL_BLOCKER_ONLY (Andrew 2026-12-19): only the commander
    -- builds wall blockers. A committed soldier of a 2+ blitz that got here
    -- by any other route leaves build_walls too. Same exit as the ready
    -- abort below.
    local _pbo = C.BLITZ_PILL_BLOCKER_ONLY and goal._blitz and blitz_2plus
                 and not goal._blitz_cmdr and state.squad_cmdr ~= nil
    if (C.BLITZ_ABORT_BUILD_ON_READY or _pbo) and goal._blitz then
      local _total, _ready = squad.blitz_ready_status(state, now, info.player_number or -1)
      _ready = _ready or 0
      if _pbo or (C.BLITZ_ABORT_BUILD_ON_READY and (_ready + 1) >= squad.blitz_min()) then
        -- Do we already have a blocker (built this take OR pre-existing) in our
        -- chosen shield slots? If so KEEP the PPT shield route: on GO we thread to
        -- the exact engage spot and fire from behind cover (firing off-spot would
        -- clip our own blockers). With nothing up yet there's no shield to fire
        -- behind, so fall back to the unshielded overwhelm charge.
        local _have_blocker = false
        if goal._wall_build_list then
          for _, _p in ipairs(goal._wall_build_list) do
            local _tt = U.ttype(_p.mx, _p.my)
            -- A friendly pill worth a wall or more is a blocker too (the
            -- terrain map does not show pills).
            if _tt == C.T_BUILDING or _tt == C.T_HALFBUILD or _tt == C.T_PILLBOX
               or require("pill_cover").square_walls(world, _p.mx, _p.my) > 0 then
              _have_blocker = true; break
            end
          end
        end
        goal.wall_shield = false
        goal.wall_mx = nil
        goal.wall_my = nil
        goal.substate = "blitz_wait"
        goal._blitz_ready_since = nil
        goal._blitz_shielded = _have_blocker or nil   -- blocker up → GO fires PPT from cover; none → charge
        state.squad_blitz_in_position = true
        print2(string.format("BLITZ_BUILD_ABORT t=%d ready_blitzers=%d (soldiers=%d/%d)>=%d [%s] idx=%s/%s have_blocker=%s -> blitz_wait (%s)%s", now, _ready + 1, _ready, _total or 0, squad.blitz_min(), squad.blitz_size_label(), tostring(goal._wall_build_idx), tostring(goal._wall_build_list and #goal._wall_build_list), tostring(_have_blocker), _have_blocker and "PPT from cover" or "unshielded charge", _pbo and " soldier pill_blocker_only" or ""))
        return
      end
    end
    -- C.ALLY_READY_SKIP_WALLS: an ally got ready on the pill while we build:
    -- drop the rest of the walls and engage.
    if require("ally_ready").go(state, goal, world, now, "build_walls") then return end
    -- Lazy init: build the wall queue once, sorted closest-to-pill first.
    if not goal._wall_build_list then
      local pots = nil
      if goal._shield_scan and goal._shield_scan.best then
        local w = goal._shield_scan.best
        if w.best_aim_idx and w.aims[w.best_aim_idx] then
          pots = w.aims[w.best_aim_idx].potential_blockers
        end
      end
      pots = pots or {}
      local sorted = {}
      for _, p in ipairs(pots) do sorted[#sorted + 1] = p end
      -- Closest-to-pill first, but slots that touch an existing friendly
      -- pill go AFTER the rest (they were already penalised in the scan;
      -- here they simply get built last, so a carried pill lands on a
      -- slot that adds cover before one that mostly adds exposure).
      if C.BLOCKER_BUILD_CLOSEST_FIRST then
        -- C.BLOCKER_BUILD_CLOSEST_FIRST (Andrew, 2026-12-20): the PT2
        -- extra cover walls (goal._pt2_bg, PT2_EXTRA_COVER_WALLS) join
        -- this queue, so every blocker of the take goes up closest to the
        -- pill first. Before, an extra wall closer than the plan walls
        -- went up last, as a background trip with the take firing (hvm23
        -- r01_g05_chew p0 t=4365: builder dead at (123,110)).
        local before = {}
        for i, p in ipairs(sorted) do before[i] = p end
        local bg = goal._pt2 and goal._pt2_bg
        if bg and bg.walls then
          for _, w in ipairs(bg.walls) do
            local seen = false
            for _, p in ipairs(sorted) do
              if p.mx == w.mx and p.my == w.my then seen = true; break end
            end
            if not seen then
              local e = { mx = w.mx, my = w.my, kind = "empty", pt2_kind = "wall",
                          xcover = true,
                          adj_friendly = shield.adjacent_friendly_pill(world, w.mx, w.my) or nil }
              sorted[#sorted + 1] = e
              before[#before + 1] = e
            end
          end
        end
        local PCo = require("pill_cover")
        local changed
        sorted, changed = PCo.order_closest_first(sorted, pmx, pmy, true)
        if changed or #before ~= #pots then
          PCo.log_blocker_order(now, pmx, pmy, "build_walls", before, sorted)
        end
      else
      table.sort(sorted, function(a, b)
        local aa = a.adj_friendly and 1 or 0
        local ab = b.adj_friendly and 1 or 0
        if aa ~= ab then return aa < ab end
        local da = (a.mx - pmx) * (a.mx - pmx) + (a.my - pmy) * (a.my - pmy)
        local db = (b.mx - pmx) * (b.mx - pmx) + (b.my - pmy) * (b.my - pmy)
        return da < db
      end)
      end
      goal._wall_build_list  = sorted
      goal._wall_build_idx   = 1
      goal._wall_build_start = now
      goal._wall_build_last_progress = now
      goal._last_wall_early  = nil  -- reset the last-wall early-end latch per build
      state._wall_shield_dispatch = nil  -- clear stale dispatch so the last-wall
                                         -- early-end can't match a prior goal's
      -- Snapshot initial tile types per slot so we can tell pre-existing cover
      -- from blockers we actually placed (used by the early-success gate — one
      -- newly-built blocker is enough — and the "0 BUILT" diagnostic banner).
      -- A friendly pill worth at least one wall (pill_cover.lua) on a slot is
      -- cover too: the terrain map does not show pills, so look for it.
      do
        local PC = require("pill_cover")
        local initial_tt = {}
        local initial_pw = {}
        local preexisting = 0
        for i, p in ipairs(sorted) do
          local tt0 = U.ttype(p.mx, p.my)
          initial_tt[i] = tt0
          initial_pw[i] = PC.square_walls(world, p.mx, p.my)
          if tt0 == C.T_BUILDING or tt0 == C.T_HALFBUILD or tt0 == C.T_PILLBOX
             or initial_pw[i] > 0 then
            preexisting = preexisting + 1
          end
        end
        goal._wall_build_initial_tt   = initial_tt
        goal._wall_build_initial_pw   = initial_pw
        goal._wall_build_preexisting  = preexisting
      end
      -- Reset the LGM-progress trackers too, otherwise they retain
      -- state from a previous build attempt on the same goal table
      -- and the give-up timer compares against stale "last seen
      -- making progress" values.
      goal._wall_build_prev_man  = nil
      goal._wall_build_prev_idx  = nil
      goal._wall_idx_started     = nil
      goal._build_decision_msg        = nil
      goal._build_decision_until      = nil
      goal._build_decision_is_failure = nil
      goal._build_timeout_total       = nil
      if BRAIN_DEBUG_MODE and BRAIN_LOG_BUILDER then
        print(string.format(TAG .. " BUILD_WALLS: queued %d walls (closest-to-pill first)",
                            #sorted))
      end
    end

    local list = goal._wall_build_list
    local idx  = goal._wall_build_idx

    -- Skip walls that are already built (could be by us, ally, or just
    -- pre-existing terrain we re-checked). Counts as progress so the
    -- give-up timer resets.
    local PC = require("pill_cover")
    while idx <= #list do
      local target = list[idx]
      local tt = U.ttype(target.mx, target.my)
      -- A pill on the slot too (pill_cover.slot_done): a slot that got a
      -- pillbox dropped on it (by us using one of the carried pills as a
      -- blocker) is just as valid a shield as a wall — even better since
      -- the pillbox actively shoots back. The terrain map does not show
      -- pills, so the old T_PILLBOX test never matched and the loop waited
      -- for a wall on the pill (player 0, ticks 15858-17090: pill #4 on
      -- (140,127), "0 built" after 250 ticks, replan). Any pill counts here,
      -- whatever its owner or health: no wall can go on it. Its cover is
      -- counted below (5 * floor(health / 5) shots for a friendly pill).
      -- PT2_START_BUILDER_SAFE: a take wall dropped for the builder's
      -- safety (pt2_attack.shield_wall_ok) is passed over too.
      if goal._pt2 and require("pt2_attack").shield_wall_skipped(goal, target.mx, target.my) then
        idx = idx + 1
        goal._wall_build_last_progress = now
        goal._wall_idx_started = nil
      elseif C.SHIELD_SLOT_FIXES and world.base_at
             and world.base_at[target.my * C.MAP_W + target.mx] then
        -- C.SHIELD_SLOT_FIXES: a base square is no slot (the engine refuses
        -- a build there); pass it over, as a slot already done.
        print2(string.format("BUILD_WALLS_BASE_SLOT t=%d idx=%d/%d slot=(%d,%d) -> next slot",
          now, idx, #list, target.mx, target.my))
        idx = idx + 1
        goal._wall_build_last_progress = now
        goal._wall_idx_started = nil
      elseif PC.slot_done(world, target.mx, target.my, tt) then
        if tt ~= C.T_BUILDING and tt ~= C.T_HALFBUILD and tt ~= C.T_PILLBOX then
          local sp = PC.pill_on_square(world, target.mx, target.my)
          print2(string.format("BUILD_WALLS_PILL_SLOT t=%d idx=%d/%d slot=(%d,%d) owner=%s hp=%s walls=%d -> next slot",
            now, idx, #list, target.mx, target.my, tostring(sp and sp.owner),
            tostring(sp and sp.health), PC.pill_walls(sp)))
        end
        idx = idx + 1
        goal._wall_build_last_progress = now
        goal._wall_idx_started = nil  -- reset per-wall sub-timer
      else
        break
      end
    end
    goal._wall_build_idx = idx
    -- Sync wall_mx/my + wall_shield so builder.lua's wall_shield
    -- dispatch can find the current target. The PPT build_walls path
    -- uses _wall_build_list (not the legacy goal.wall_mx), so without
    -- this the builder never enters wall_shield mode and the LGM sits
    -- idle for the entire build_walls phase.
    if idx <= #list then
      goal.wall_mx     = list[idx].mx
      goal.wall_my     = list[idx].my
      goal.wall_shield = true
    else
      goal.wall_mx     = nil
      goal.wall_my     = nil
      goal.wall_shield = nil
    end

    -- Build-progress heartbeat: every 25 ticks dump the current wall target, its
    -- tile type, the LGM's status/position + distance to the wall, the tank's
    -- distance to the wall, and how long since the give-up timer last reset. Lets
    -- us see WHY a wall round-trip takes hundreds of ticks (LGM traveling far,
    -- stuck against terrain, or oscillating) instead of guessing from transitions.
    if BRAIN_DEBUG_MODE and (now % 25 == 0) and idx <= #list then local _hw=list[idx].mx; local _hh=list[idx].my; local _lx=info.man_x and (bit.rshift(info.man_x, 8)) or -1; local _ly=info.man_y and (bit.rshift(info.man_y, 8)) or -1; print2(string.format("BUILD_HB t=%d idx=%d/%d wall=(%d,%d) wtt=%d man=%s lgm=(%d,%d) lgm2wall=%d tank=(%d,%d) tank2wall=%d pill=(%d,%d) prog_age=%d", now, idx, #list, _hw, _hh, U.ttype_peek(_hw,_hh), tostring(info.man_status), _lx, _ly, (_lx>=0 and (math.abs(_lx-_hw)+math.abs(_ly-_hh)) or -1), tmx, tmy, math.abs(tmx-_hw)+math.abs(tmy-_hh), pmx, pmy, now-(goal._wall_build_last_progress or now))) end

    -- Per-wall sub-timeout: if a single queue entry has been the
    -- current target for WALL_STALL_TICKS without finishing, skip to
    -- the next one. Catches unreachable walls (LGM can't get there),
    -- builder safety rejections (danger / no trees / pill nearby),
    -- etc., without waiting on the overall give-up window.
    local WALL_STALL_TICKS = 250  -- ~5 s @ 50 Hz
    if idx <= #list then
      local target = list[idx]
      local cur_tt = U.ttype(target.mx, target.my)
      if not goal._wall_idx_started then
        goal._wall_idx_started = now
        goal._wall_idx_prev_tt = cur_tt
      elseif goal._wall_idx_prev_tt ~= cur_tt then
        -- Tile type changed (e.g. forest harvested → grass) — that's
        -- real LGM progress on this slot. Reset the per-wall timer
        -- so the BUILD round-trip after a harvest doesn't trip the
        -- stall and skip a slot we're actively working on.
        if BRAIN_DEBUG_MODE then
          print2(string.format(
            "WALL_RESET_TT t=%d idx=%d/%d slot=(%d,%d) tt:%d->%d age=%d",
            now, idx, #list, target.mx, target.my,
            goal._wall_idx_prev_tt, cur_tt,
            now - (goal._wall_idx_started or now)))
        end
        goal._wall_idx_started = now
        goal._wall_idx_prev_tt = cur_tt
      elseif (now - goal._wall_idx_started) > WALL_STALL_TICKS then
        if BRAIN_DEBUG_MODE and BRAIN_LOG_BUILDER then
          print(string.format(TAG ..
            " BUILD_WALLS: wall %d/%d at (%d,%d) stalled (%d ticks, tt=%d), skipping",
            idx, #list, target.mx, target.my, WALL_STALL_TICKS, cur_tt))
        end
        -- Detailed post-mortem: dump everything we knew about this
        -- slot at the moment the per-wall timer tripped, so we can see
        -- WHY the LGM never moved it to T_BUILDING/T_HALFBUILD.  Goes
        -- to print2 unconditionally (in BRAIN_DEBUG_MODE) so it lands
        -- in the per-bot log without needing BRAIN_LOG_BUILDER set.
        if BRAIN_DEBUG_MODE then
          local skip = state._wall_shield_skip
          local skip_age   = skip and (now - (skip.tick or 0)) or -1
          local skip_dump  = "none"
          if skip then
            skip_dump = string.format(
              "wall=(%s,%s) trees=%s/%s reach=%s safe=%s angry=%s force=%s",
              tostring(skip.wx), tostring(skip.wy),
              tostring(skip.trees_have), tostring(skip.trees_need),
              tostring(skip.can_reach), tostring(skip.path_safe),
              tostring(skip.angry_pill_close), tostring(skip.force_mode))
          end
          print2(string.format(
            "WALL_STALL_TRIP t=%d idx=%d/%d slot=(%d,%d) tt=%d man_status=%s trees=%s skip_age=%d skip=%s",
            now, idx, #list, target.mx, target.my, cur_tt,
            tostring(info.man_status), tostring(info.trees),
            skip_age, skip_dump))
        end
        idx = idx + 1
        goal._wall_build_idx = idx
        goal._wall_idx_started = nil
        goal._wall_idx_prev_tt = nil
      end
    end

    -- LGM round-trip: any change in man_status between ticks counts as
    -- progress. So a successful dispatch (in -> out) AND the LGM coming
    -- back to the tank (out -> in) both reset the give-up timer. Lets
    -- a pillbox-shielded build that requires multiple LGM trips run
    -- as long as the LGM keeps moving.
    local cur_man_status = info.man_status or 0
    if goal._wall_build_prev_man ~= nil and
       goal._wall_build_prev_man ~= cur_man_status then
      goal._wall_build_last_progress = now
      -- Also reset the per-wall stall timer: any LGM transition
      -- (going out / returning to tank) is real work on the current
      -- slot. Without this, a wall that needs harvest+build (two
      -- round-trips ≈ 10s) trips the 5s WALL_STALL even though the
      -- LGM is genuinely moving on its behalf.
      if BRAIN_DEBUG_MODE then
        local idx_dbg = goal._wall_build_idx or 0
        local list_dbg = goal._wall_build_list and #goal._wall_build_list or 0
        print2(string.format(
          "WALL_RESET_LGM t=%d idx=%d/%d man_status:%d->%d",
          now, idx_dbg, list_dbg,
          goal._wall_build_prev_man, cur_man_status))
      end
      if goal._wall_idx_started then
        goal._wall_idx_started = now
      end
    end
    goal._wall_build_prev_man = cur_man_status
    -- Wall target advancement (idx incremented above) is already
    -- captured by the in-loop progress reset, but record it explicitly
    -- here too for any future case where the queue is mutated outside
    -- this block.
    if goal._wall_build_prev_idx ~= nil and
       goal._wall_build_prev_idx ~= idx then
      goal._wall_build_last_progress = now
    end
    goal._wall_build_prev_idx = idx

    -- Hard timeout: if NO progress (no wall built, no LGM transition)
    -- in BUILD_GIVE_UP_TICKS (~10 sec at 50 Hz), proceed without the
    -- rest. Avoids hanging the attack flow when trees are short, the
    -- LGM is genuinely dead, or the build site is unreachable.
    local BUILD_GIVE_UP_TICKS = 500
    local stalled = (now - goal._wall_build_last_progress) > BUILD_GIVE_UP_TICKS

    -- Stash for the per-tick draw block below; it owns rendering so
    -- the countdown shows even at the moment we transition out (and
    -- stays put across substate flips while the goal still has the
    -- build state populated).
    goal._build_timeout_total = BUILD_GIVE_UP_TICKS

    -- Early success: a single blocker is enough for a protected take. As soon as
    -- we've NEWLY placed at least PPT_BLOCKERS_ENOUGH completed blocker(s) — a
    -- wall or a dropped pillbox on a slot that wasn't cover when we started —
    -- end the build phase successfully instead of grinding through the rest of
    -- the queue. (Counts only T_BUILDING/T_PILLBOX, not a still-rising halfwall.)
    -- A friendly pill worth at least one wall on a slot counts as a blocker
    -- (pill_cover.slot_blocker).
    local newly_built = 0
    do
      local initial_tt = goal._wall_build_initial_tt or {}
      local initial_pw = goal._wall_build_initial_pw or {}
      for i, p in ipairs(list) do
        local tt1 = U.ttype(p.mx, p.my)
        local now_block = PC.slot_blocker(world, p.mx, p.my, tt1)
        local was_block = (initial_tt[i] == C.T_BUILDING or initial_tt[i] == C.T_HALFBUILD or initial_tt[i] == C.T_PILLBOX)
                          or (initial_pw[i] or 0) > 0
        if now_block and not was_block then newly_built = newly_built + 1 end
      end
    end
    -- One blocker is "enough" cover ONLY when a blitz overwhelm is actually
    -- happening — the soldiers share the pill's fire. Solo (or before anyone is
    -- committed) we still need the full planned shield. Gate the early success
    -- on a blitz being underway: either enough blitzers are READY to charge
    -- (the per-bot party MIN — commander counts as 1, so +1 below), OR at
    -- least PPT_BLOCKERS_ENOUGH_MIN_INWAIT soldier(s) are already parked in
    -- blitz_wait while we (the commander) keep building.
    local _bt, _bready, _bmb, _bun, _binwait =
      squad.blitz_ready_status(state, now, info.player_number or -1, info)
    local blitz_supported = goal._blitz and (
         ((_bready or 0) + 1) >= squad.blitz_min()
      or (_binwait or 0) >= (C.PPT_BLOCKERS_ENOUGH_MIN_INWAIT or 1))
    local built_enough = newly_built >= (C.PPT_BLOCKERS_ENOUGH or 1)
                         and blitz_supported
    if built_enough and idx <= #list and not stalled then
      print2(string.format("BUILD_WALLS_EARLY_DONE t=%d newly_built=%d >= %d (one blocker is enough; ready=%d+1 >= min=%d, or inwait=%d) [%s] idx=%d/%d", now, newly_built, C.PPT_BLOCKERS_ENOUGH or 1, _bready or 0, squad.blitz_min(), _binwait or 0, squad.blitz_size_label(), idx, #list))
    end

    -- Cover-sufficient: a friendly pill on a slot is worth floor(health / 5)
    -- walls of SHIELD_WALL_COVER_SHOTS (5) shots each (pill_cover.slot_cover_shots), so a
    -- 15-health pill is 15 shots, a 10-health pill 10 and a 4-health pill 0.
    -- Sum the current cover among the slots in shots and stop the build the
    -- moment it reaches PPT_COVER_TARGET_SHOTS — so one full-health
    -- dropped/pre-existing pill ends it immediately, a 10-health pill needs one
    -- wall more, while a walls-only shield still builds out to three walls.
    -- Independent of the blitz gate (real cover is real cover, solo or not).
    local cover_shots = 0
    for _, p in ipairs(list) do
      cover_shots = cover_shots + PC.slot_cover_shots(world, p.mx, p.my, U.ttype(p.mx, p.my))
    end
    local cover_enough = cover_shots >= (C.PPT_COVER_TARGET_SHOTS or 15)
    if cover_enough and idx <= #list and not stalled then
      print2(string.format("BUILD_WALLS_COVER_DONE t=%d cover=%d >= %d shots (pill=5*floor(hp/5)/wall=5) idx=%d/%d", now, cover_shots, C.PPT_COVER_TARGET_SHOTS or 15, idx, #list))
    end

    -- Last-wall early end: we're on the FINAL blocker of a multi-wall shield
    -- (>=1 other blocker already up so the tank has cover), the LGM has been
    -- SENT OUT specifically for THIS last blocker, and the estimated round-trip
    -- for it to reach the slot, build, and walk back is short. Then don't sit
    -- idle on the last wall + the walk home — proceed with the take in parallel
    -- (the engine finishes the in-flight build even after we leave build_walls;
    -- leaving only suppresses NEW dispatches, it doesn't recall the LGM).
    --
    -- "Sent out for the last blocker" = the builder's most recent wall dispatch
    -- targets this exact slot with a blocker action (BUILD or PBOX — NOT FARM, a
    -- forest harvest means the wall isn't going up yet), AND the LGM has left the
    -- tank to do it. Without the dispatch match we could skip while the LGM is
    -- merely walking back from a PREVIOUS wall (idx just advanced to the last
    -- slot but it was never dispatched), abandoning the last blocker entirely.
    local last = list[#list]
    local disp = state._wall_shield_dispatch
    local sent_for_last = disp and (disp.action == "BUILD" or disp.action == "PBOX")
                          and disp.wx == last.mx and disp.wy == last.my
    if not goal._last_wall_early and idx == #list and #list >= 2 and not stalled
       and sent_for_last
       and info.man_status ~= C.LGM_INTANK and info.man_status ~= C.LGM_DEAD
       and info.man_x and (now % 10 == 0) then
      local tmx_t, tmy_t = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
      local lgm_mx, lgm_my = bit.rshift(info.man_x, 8), bit.rshift(info.man_y, 8)
      local to_wall = cpf.lgm_travel_ticks_map(lgm_mx, lgm_my, last.mx, last.my,
        last.mx, last.my, C.WALL_SHIELD_LGM_MAX_TICKS, C.WALL_SHIELD_LGM_STUCK_TICKS)
      local back = cpf.lgm_travel_ticks_map(last.mx, last.my, tmx_t, tmy_t,
        last.mx, last.my, C.WALL_SHIELD_LGM_MAX_TICKS, C.WALL_SHIELD_LGM_STUCK_TICKS)
      if to_wall and to_wall > 0 and back and back > 0 then
        local round_trip = to_wall + (C.LGM_BUILD_TIME or 0) + back
        if round_trip <= (C.PPT_LAST_WALL_EARLY_TICKS or 250) then
          goal._last_wall_early = true
        end
        print2(string.format("LAST_WALL_EARLY t=%d idx=%d/%d to_wall=%d build=%d back=%d rt=%d <= %d ? %s",
          now, idx, #list, to_wall, C.LGM_BUILD_TIME or 0, back, round_trip,
          C.PPT_LAST_WALL_EARLY_TICKS or 250, tostring(goal._last_wall_early == true)))
      end
    end

    -- Pill take v2 (goal._pt2, master on only): every planned wall must
    -- stand in our map before the tank leaves the hold point to fire. No
    -- early ends (one blocker, cover target, last wall in flight). When the
    -- queue ends or stalls with a wall missing, ban this angle and plan
    -- again (blocked_line_replan; SANITY_PILL_REPLANS_MAX gives up).
    if goal._pt2 and not goal._charge_now then
      -- PT2_START_BUILDER_SAFE: the walls dropped for the builder's safety
      -- are not missing; the take goes on with the rest
      local PA = require("pt2_attack")
      local live = list
      if goal._pt2_shield_skip then
        live = {}
        for _, p in ipairs(list) do
          if not PA.shield_wall_skipped(goal, p.mx, p.my) then live[#live + 1] = p end
        end
      end
      local missing = 0
      for _, p in ipairs(live) do
        -- C.BLOCKER_BUILD_CLOSEST_FIRST: an extra cover wall in the queue
        -- (p.xcover) stays optional, as in its background list: not missing
        if not p.xcover
           and PC.slot_cover_shots(world, p.mx, p.my, U.ttype(p.mx, p.my)) <= 0 then
          missing = missing + 1
        end
      end
      built_enough, cover_enough = false, false
      goal._last_wall_early = nil
      if missing == 0 then
        if idx <= #list then
          print2(string.format("PT2_WALLS_UP t=%d walls=%d idx=%d/%d", now, #list, idx, #list))
        end
        idx = #list + 1
      elseif PA.start_now_check(goal, world, info, now, live, state) then
        -- PT2_START_WHILE_BUILDING: the armour holds the shells that get
        -- through; the builder builds the rest while the take goes on
        idx = #list + 1
      elseif idx > #list or stalled then
        local abandon, bucket, tries = blocked_line_replan(state, goal, pmx, pmy, now)
        print2(string.format("PT2_WALLS_MISSING t=%d missing=%d/%d stalled=%s replans=%d -> %s",
          now, missing, #list, tostring(stalled), tries, abandon and "give up" or "plan again"))
        if abandon then
          clear_attack_goal(state, "pill take v2: planned walls could not be built")
        end
        return
      end
      -- PT2_DBL_NEED_BLOCKER (Andrew 2026-12-18): the queue is done (every
      -- build up, or dropped for the builder's safety) and a double take
      -- has no blocker standing: abort as PT2_WALLS_MISSING does (ban this
      -- angle, plan again with the map as it is now)
      if idx > #list and PA.dbl_no_blocker(goal, world, now, "build_walls_end",
                                            "abort: ban angle, plan again", state, info) then
        local abandon, bucket, tries = blocked_line_replan(state, goal, pmx, pmy, now)
        print2(string.format("PT2_DBL_NO_BLOCKER_REPLAN t=%d ban=%s replans=%d -> %s",
          now, tostring(bucket), tries, abandon and "give up" or "plan again"))
        if abandon then
          clear_attack_goal(state, "pill take v2: double take with no blocker")
        end
        return
      end
    end
    -- CHARGE NOW: stop building; what stands is the shield.
    if idx > #list or stalled or built_enough or goal._last_wall_early or cover_enough
       or goal._charge_now then
      -- Debug-only: tally built / pre-existing / unbuilt for the on-screen
      -- decision banner. The brain itself doesn't act on these counts.
      if BRAIN_DEBUG_MODE then
        local list_n        = #list
        local initial_tt    = goal._wall_build_initial_tt or {}
        local preexisting_n = goal._wall_build_preexisting or 0
        local built_n, unbuilt_n = 0, 0
        local initial_pw = goal._wall_build_initial_pw or {}
        for i, p in ipairs(list) do
          local tt0 = initial_tt[i]
          local tt1 = U.ttype_peek(p.mx, p.my)
          local final_is_wall = (tt1 == C.T_BUILDING or tt1 == C.T_HALFBUILD or tt1 == C.T_PILLBOX)
                                or PC.square_walls(world, p.mx, p.my) > 0
          local initial_was_wall = (tt0 == C.T_BUILDING or tt0 == C.T_HALFBUILD or tt0 == C.T_PILLBOX)
                                   or (initial_pw[i] or 0) > 0
          if final_is_wall and not initial_was_wall then
            built_n = built_n + 1
          elseif not final_is_wall then
            unbuilt_n = unbuilt_n + 1
          end
        end
        if BRAIN_LOG_BUILDER then
          if stalled then
            print(string.format(TAG .. " BUILD_WALLS: stalled (no progress in %d ticks), proceeding to aim — built=%d preexist=%d unbuilt=%d/%d",
                                BUILD_GIVE_UP_TICKS, built_n, preexisting_n, unbuilt_n, list_n))
          else
            print(string.format(TAG .. " BUILD_WALLS: complete after %d ticks — built=%d preexist=%d unbuilt=%d/%d, proceeding to aim",
                                now - goal._wall_build_start, built_n, preexisting_n, unbuilt_n, list_n))
          end
        end
        -- Clear "WHY 0 BUILT" banner. Pinned for ~10s so the user can
        -- read it without scrubbing — red so it stands out against the
        -- normal yellow build_decision_banner.
        if built_n == 0 then
          local why
          if list_n == 0 then
            why = "queue empty (no potential blockers from shield scan)"
          elseif preexisting_n == list_n then
            why = string.format("all %d slots already pre-existing — no build was needed", list_n)
          else
            local skip = state._wall_shield_skip
            local parts = {}
            if skip and (now - (skip.tick or 0)) < BUILD_GIVE_UP_TICKS + 50 then
              if skip.angry_pill_close   then parts[#parts + 1] = "ANGRY_PILL" end
              if not skip.has_trees      then parts[#parts + 1] =
                string.format("TREES(%d/%d)", skip.trees_have or 0, skip.trees_need or 0) end
              if not skip.can_reach      then parts[#parts + 1] = "NO_REACH" end
              if not skip.path_safe      then parts[#parts + 1] = "UNSAFE_PATH" end
            end
            -- Detail for the "no skip reason" cases: LGM status + position +
            -- distance to the slot it was last told to build, and whether a
            -- build was actually dispatched recently (vs never tried). This
            -- distinguishes "builder kept dispatching BUILD but the wall never
            -- went up (LGM stuck/dying en route / engine refused)" from
            -- "builder never dispatched (silent no-reach)".
            local function lgm_detail()
              local d = {}
              local ms  = info.man_status
              local mss = (ms == C.LGM_INTANK and "in_tank")
                       or (ms == C.LGM_DEAD and "DEAD") or "ground"
              d[#d + 1] = "LGM=" .. mss
              local disp = state._wall_shield_dispatch
              local lmx, lmy
              if info.man_x and info.man_y then
                lmx, lmy = bit.rshift(info.man_x, 8), bit.rshift(info.man_y, 8)
                d[#d + 1] = string.format("LGM@(%d,%d)", lmx, lmy)
              end
              if disp and (now - (disp.tick or 0)) < 600 then
                d[#d + 1] = string.format("last_dispatch=%s@(%d,%d) %dt ago",
                  disp.action or "?", disp.wx or 0, disp.wy or 0, now - (disp.tick or 0))
                if lmx and disp.wx then
                  d[#d + 1] = string.format("LGM_dist_to_slot=%d",
                    math.abs(lmx - disp.wx) + math.abs(lmy - disp.wy))
                end
              else
                d[#d + 1] = "no recent build dispatch"
                -- Why did the builder decline? builder.M.decide records the
                -- reason for every silent bail (inboat / next_step_water /
                -- wall_shield_no_target / lgm_not_in_tank / ...).
                local nd = state._builder_no_dispatch
                if nd and (now - (nd.tick or 0)) < 300 then
                  d[#d + 1] = string.format("decline=%s(mode=%s)", nd.why or "?", tostring(nd.mode))
                else
                  d[#d + 1] = "decline=builder_not_consulted"
                end
              end
              return table.concat(d, " ")
            end
            if stalled then
              if #parts > 0 then
                why = string.format("stalled %dt — last skip: %s — %d/%d unbuilt",
                                    BUILD_GIVE_UP_TICKS, table.concat(parts, "+"),
                                    unbuilt_n, list_n)
              else
                why = string.format("stalled %dt, no recent skip — %d/%d unbuilt [%s]",
                                    BUILD_GIVE_UP_TICKS, unbuilt_n, list_n, lgm_detail())
              end
            else
              if #parts > 0 then
                why = string.format("per-wall stall (5s each) — last skip: %s — %d/%d unbuilt",
                                    table.concat(parts, "+"), unbuilt_n, list_n)
              else
                why = string.format("per-wall stall (5s each), no recent skip — %d/%d unbuilt [%s]",
                                    unbuilt_n, list_n, lgm_detail())
              end
            end
          end
          goal._build_decision_msg = "BUILD_WALLS 0 BUILT: " .. why
          goal._build_decision_until = now + 500   -- ~10s @ 50Hz
          goal._build_decision_is_failure = true   -- viz reads this for red color
          -- print2 (not print) so the stall — including lgm_detail's decline=
          -- reason — lands in print2_bot<N>.log, greppable per tick, instead
          -- of only stdout + the on-screen banner.
          print2(TAG .. " t=" .. tostring(now) .. " " .. goal._build_decision_msg)
        end
      end
      goal.wall_shield = false
      goal.wall_mx = nil
      goal.wall_my = nil
      -- Shield built. A blitz now rallies (blitz_wait → GO) — the call stayed
      -- joinable through the whole build, so any soldier who joined waits with us
      -- and we fire together on GO (PPT fires from behind the shield). A non-blitz
      -- take goes straight to the normal PPT firing path (aim), identical to main.
      if goal._blitz then
        goal.substate = "blitz_wait"
        goal._blitz_ready_since = nil
        -- Shielded only if a blocker is actually present (normal completion built
        -- one — cover_shots > 0; a stalled/empty build may have none, in which
        -- case GO should overwhelm-charge rather than thread to a coverless spot).
        goal._blitz_shielded = ((cover_shots or 0) > 0) and true or nil
        state.squad_blitz_in_position = true
      else
        goal.substate = "aim"
        goal.aim_tick = now
        goal._aim_locked = nil
      end
    else
      -- Point the builder at the current target wall.
      local target = list[idx]
      goal.wall_shield = true
      goal.wall_mx = target.mx
      goal.wall_my = target.my
    end
    -- Fall through to draw.
  end

  -- ══════════════════════════════════════════════════════════════════
  -- charge: accelerate toward standoff, let auto-slowdown stop us
  -- ══════════════════════════════════════════════════════════════════
  if goal.substate == "charge" then
    if not goal.standoff_mx then
      goal.substate = "plan_position"
    end
    -- Record shell count and pill HP at start of charge for swerve trigger.
    -- Decide intent NOW: if bullets we'll fire >= pill HP, we're going for a
    -- confirmed kill; otherwise we're just chipping (defensive swerve later).
    if not goal._charge_shells then
      commit_soak_finish(goal, state, info)   -- one-time soak/swerve decision (legacy commit point)
      goal._charge_shells = info.shells
      local pill_hp_now = pill and pill.health or 15
      goal._bullets_needed = math.min(10, pill_hp_now)
      goal._kill_attempt = (goal._bullets_needed >= pill_hp_now)
      goal._attack_start_tick = now
      -- Stash for the swerve-duration override below — low-HP pills get
      -- shorter swerves since the kill is fast and we don't need a long
      -- evasion window.
      goal._charge_start_hp = pill_hp_now
      -- Charge stall give-up tracker (mirrors approach): reset on charge entry.
      -- Closest squared distance to the pill + lowest pill HP seen so far.
      goal._charge_last_progress = now
      goal._charge_best_d2 = nil
      goal._charge_best_hp = pill_hp_now
    end

    -- Cumulative return-fire hits taken during the charge (armour drop),
    -- mirroring shoot_pill/engage. Feeds the flag-gated defensive swerve below.
    if not goal._charge_armour then goal._charge_armour = info.armour end
    -- Count actual HITS (one per tick our armour drops), not armour points — a
    -- single pill shell is ~5 armour, so the old armour-delta sum tripped the
    -- "N hits" swerve on the very first hit.
    if info.armour < goal._charge_armour then goal._charge_hits_total = (goal._charge_hits_total or 0) + 1 end
    goal._charge_armour     = info.armour

    -- Charge stall give-up: abort if we close NO distance to the pill AND drop
    -- NO pill HP for ~5s. The condition-based aborts below only fire on a
    -- blocked shot path / out-of-shells; a charge that's movement-wedged (e.g. a
    -- wall blocks the standoff) hits none of them and would otherwise sit there
    -- grinding shells / to death. This backstops that. Mirrors approach's stall.
    do
      local CHARGE_STALL_GIVE_UP_TICKS = 250   -- ~5s @ 50Hz
      if not goal._charge_last_progress then goal._charge_last_progress = now end
      local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
      local ddx, ddy = tmx - pmx, tmy - pmy
      local d2 = ddx * ddx + ddy * ddy
      local php = pill and pill.health or 0
      local progressed = false
      if not goal._charge_best_d2 or d2 < goal._charge_best_d2 then goal._charge_best_d2 = d2; progressed = true end
      if not goal._charge_best_hp or php < goal._charge_best_hp then goal._charge_best_hp = php; progressed = true end
      if progressed then goal._charge_last_progress = now end
      if (now - goal._charge_last_progress) > CHARGE_STALL_GIVE_UP_TICKS then
        print2(string.format("CHARGE_ABORT_STALL no progress for %dt d=%.0f hp=%d pill=(%d,%d)", CHARGE_STALL_GIVE_UP_TICKS, math.sqrt(d2), php, pmx, pmy))
        clear_attack_goal(state, "charge stalled - no progress")
        return
      end
    end

    -- C.CHARGE_BLOCKED_REPLAN (Andrew, 2026-12-07; 20261207_003915_2_shakedown_oil
    -- bot1 t=23255-23383): the tank pushes into a live pill / wall on its drive
    -- line to the standoff and does not move. CHARGE_LEEWAY saw the obstacle
    -- but kept the spot; STUCK_FLEE fired 128 ticks later and the soldier left
    -- the blitz. Now: moved less than 0.1 tile for CHARGE_BLOCKED_TICKS while
    -- the line from the tank to the standoff is blocked (M.drive_line_blocked)
    -- -> ban the angle and pick another spot (blocked_line_replan; give up
    -- after SANITY_PILL_REPLANS_MAX spots).
    if C.CHARGE_BLOCKED_REPLAN and goal.standoff_fx and goal.standoff_fy then
      local tfx, tfy = info.tankx / 256.0, info.tanky / 256.0
      local lx, ly = goal._cbr_fx, goal._cbr_fy
      if not lx or (tfx - lx) * (tfx - lx) + (tfy - ly) * (tfy - ly) > 0.01 then
        goal._cbr_fx, goal._cbr_fy, goal._cbr_since = tfx, tfy, now
      elseif now - (goal._cbr_since or now) >= (C.CHARGE_BLOCKED_TICKS or 50) then
        local sfx, sfy = goal.standoff_fx, goal.standoff_fy
        local smx, smy = math.floor(sfx), math.floor(sfy)
        local far = (tfx - sfx) * (tfx - sfx) + (tfy - sfy) * (tfy - sfy) > 0.25
        local bl, bmx, bmy, what = false, nil, nil, nil
        if far then
          bl, bmx, bmy, what = M.drive_line_blocked(world, tfx, tfy, sfx, sfy, smx, smy)
        end
        if bl then
          goal._cbr_fx, goal._cbr_fy, goal._cbr_since = nil, nil, nil
          local abandon, bucket, tries = blocked_line_replan(state, goal, pmx, pmy, now)
          print2(string.format("CHARGE_BLOCKED_REPLAN t=%d pill=(%d,%d) tank=(%.2f,%.2f) standoff=(%.2f,%.2f) by=%s@(%d,%d) still=%dt -> %s (ban=%s try %d/%d)",
            now, pmx, pmy, tfx, tfy, sfx, sfy, tostring(what), bmx, bmy,
            C.CHARGE_BLOCKED_TICKS or 50, abandon and "abandon" or "replan",
            tostring(bucket), tries or 0, C.SANITY_PILL_REPLANS_MAX or 3))
          if abandon then
            clear_attack_goal(state, "charge blocked on the drive line")
            return
          end
          if goal._blitz then goal._blitz_brj_resync = true end
          return
        end
      end
    end

    -- Shot-path obstacle check: every tick, simulate the shell path
    -- and count obstacles. Updates _bullets_needed so the swerve
    -- trigger accounts for walls/trees that need clearing before the
    -- shell reaches the pill. During charge the tank is still closing,
    -- so "not reached" is normal — only abort on impassable obstacles
    -- or insufficient ammo when the shot DOES reach.
    do
      local pill_hp_live = pill and pill.health or 0
      -- C.SHOOT_PILL_ABORT_FIX: credit trees / walls our shells in flight
      -- will clear (same as shoot_pill). raw_obs = the old count, for the log.
      local obstacle_shots, obstacle_reason, reached, raw_obs = shot_path_obstacle_count(
        info, goal, world, nil, nil, nil, nil, nil,
        goal._clear_hits_tick == now and goal._clear_hits or nil)
      if obstacle_shots == math.huge then
        -- ── Step 0 of the blocked-line ladder: are we even there yet? ──
        -- loss_b6 bot3 t=9483: the blitz commander was 8 tiles short of its
        -- standoff on pill (129,130), still driving in with the gun swinging,
        -- when the live line clipped a second pill at (130,131) for a single
        -- tick. This check fired, binned the whole take, and the soldier charged
        -- alone. A bad angle mid-approach usually resolves itself further in, so
        -- do not ask the question until the tank is actually at its firing spot.
        -- The 250-tick CHARGE_ABORT_STALL above stays the safety net for a
        -- charge that never gets anywhere.
        local sfx = goal.standoff_fx or (goal.standoff_mx and (goal.standoff_mx + 0.5))
        local sfy = goal.standoff_fy or (goal.standoff_my and (goal.standoff_my + 0.5))
        local at_spot = true
        if sfx and sfy then
          local tfx, tfy = info.tankx / 256.0, info.tanky / 256.0
          local sdx, sdy = tfx - sfx, tfy - sfy
          local tol = C.CHARGE_SHOT_CHECK_AT_SPOT_TILES or 1.0
          at_spot = (sdx * sdx + sdy * sdy) <= (tol * tol)
          if not at_spot then
            -- Driven PAST the standoff (a charge often overshoots inward) counts
            -- as arrived too: we are as close to the pill as the plan wanted.
            local pcx, pcy = pmx + 0.5, pmy + 0.5
            local tdx, tdy = tfx - pcx, tfy - pcy
            local qdx, qdy = sfx - pcx, sfy - pcy
            at_spot = (tdx * tdx + tdy * tdy) <= (qdx * qdx + qdy * qdy)
          end
        end
        if at_spot or C.CHARGE_LEEWAY then
          -- Step 1: try the pill's other aim points from where we are standing.
          -- C.CHARGE_LEEWAY: from where the tank will stop, while it is still
          -- moving, and before it reaches the spot too (charge_leeway).
          local ladder
          if C.CHARGE_LEEWAY then
            ladder = charge_leeway(state, goal, world, info, pmx, pmy, now, at_spot, obstacle_reason)
          else
            ladder = try_reaim(state, goal, world, info.tankx, info.tanky,
                               pmx, pmy, now, "CHARGE", obstacle_reason)
          end
          if ladder == "blocked" then
            -- Step 2: nothing on this pill is shootable from this spot. Ban the
            -- angle and go find another spot; only give the take up once
            -- SANITY_PILL_REPLANS_MAX spots have failed.
            local abandon, bucket, tries =
              blocked_line_replan(state, goal, pmx, pmy, now)
            if abandon then
              print(string.format(TAG .. " CHARGE: impassable obstacle — %s, no clear aim from %d spots, aborting", obstacle_reason, tries))
              print2(string.format("CHARGE_ABORT_OBSTACLE t=%d reason=%s pill=(%d,%d) after %d blocked spots",
                now, obstacle_reason, pmx, pmy, tries))
              clear_attack_goal(state, "shot path blocked: " .. obstacle_reason)
              return
            end
            print2(string.format("CHARGE_BLOCKED_AT_SPOT t=%d pill=(%d,%d) obstacle=%s tank=(%d,%d) banned=%s spots=%d -> replan",
              now, pmx, pmy, tostring(obstacle_reason),
              bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8),
              bucket and string.format("%d..%d", (bucket - 5) % 360, (bucket + 5) % 360) or "none",
              tries))
            return
          end
        end
        -- Blocked but not aborting: skip the ammo bookkeeping this tick
        -- (obstacle_shots is math.huge, so total_needed would be nonsense and
        -- CHARGE_ABORT_SHELLS would fire on a line we are still fixing).
        reached = false
      end
      if reached then
        local total_needed = obstacle_shots + pill_hp_live
        -- Credit in-flight on-target shells (left inventory, pill_hp not yet
        -- reduced) so info.shells doesn't undercount and false-abort.
        local in_flight = goal._on_target_in_flight or 0
        local avail_shots = info.shells + in_flight
        if C.SHOOT_PILL_ABORT_FIX and avail_shots >= total_needed
           and info.shells + (goal._on_target_in_flight_raw or in_flight) < (raw_obs or obstacle_shots) + pill_hp_live
           and goal._abort_fix_logged ~= info.shells then
          goal._abort_fix_logged = info.shells   -- once per shell count, not every tick
          print2(string.format("CHARGE_ABORT_FIX_KEEP t=%d obstacles=%d (old %d) hp=%d have=%d inflight=%d (old %d) pill=(%d,%d)",
            now, obstacle_shots, raw_obs or obstacle_shots, pill_hp_live, info.shells,
            in_flight, goal._on_target_in_flight_raw or in_flight, pmx, pmy))
        end
        -- In a 2+ blitz, don't abort for insufficient ammo: the ally(ies) share the
        -- finishing shells, so the team's combined fire can drop the pill even when
        -- OUR magazine alone can't. Only a solo (or lone-"blitz"-of-one) take needs
        -- enough shells on its own — there, bail and let refuel replan take over.
        -- CHARGE NOW IGNORES SAFETY: no shell abort, it goes in anyway.
        -- SOLO_SHELL_ABORT false (Virus horde): no shell abort either.
        if avail_shots < total_needed and not blitz_2plus and C.SOLO_SHELL_ABORT
           and not (goal._charge_now and C.CHARGE_NOW_IGNORE_SAFETY) then
          print(string.format(TAG .. " CHARGE: not enough shells (%d obstacles + %d hp = %d needed, have %d + %d in-flight = %d) — aborting",
            obstacle_shots, pill_hp_live, total_needed, info.shells, in_flight, avail_shots))
          print2(string.format("CHARGE_ABORT_SHELLS obstacles=%d hp=%d needed=%d have=%d inflight=%d avail=%d pill=(%d,%d)",
            obstacle_shots, pill_hp_live, total_needed, info.shells, in_flight, avail_shots, pmx, pmy))
          require("orders").note_short_take(state, goal, total_needed, pill_hp_live)
          clear_attack_goal(state, "not enough shells to finish take")
          return
        end
        goal._bullets_needed = total_needed
      end
    end

    -- Immediate swerve trigger.  New rule (replaces fired >= bullets_needed):
    -- pill dead OR the count of currently-in-flight on-target shells covers
    -- the remaining pill HP.  C/D = _on_target_in_flight / pill.health.
    -- update_shot_accounting re-simulates each in-flight shell against
    -- live terrain every tick, so if a tree grows into the trajectory or
    -- the shell dies short, it drops back out of in_flight and the gate
    -- naturally fails — we fire a replacement next reload.  Steering's
    -- pre-fire predictor (see steering.lua charge/shoot_pill/engage) may
    -- have already entered swerve this same tick on the just-fired killing
    -- shot; this gate handles the case where prediction didn't apply
    -- (e.g. shell tracker confirmed an off-target shot's status flip).
    local bullets_fired = (goal._charge_shells or info.shells) - info.shells
    local pill_hp = pill and pill.health or 0
    local on_target_in_flight = goal._on_target_in_flight or 0
    -- Keep firing until the pill is ACTUALLY dead — don't swerve off on the
    -- in-flight prediction (on_target_in_flight >= hp), which stops one shot
    -- short if any in-flight shell diverges. Swerve only once hp hits 0.
    if pill_hp <= 0 then
      -- Pill-suicider: no kill swerve either — it goes straight from charging
      -- the pill to capturing the body (same handoff the swerve-done block runs).
      if state.is_pill_suicider then
        suicider_kill_handoff(goal, state, world, info, now, "charge")
        return
      end
      -- Blitz-only-when-hit: an undamaged committed 3+ blitzer likewise does NOT
      -- peel on the kill -- it commits onto the corpse and captures. The dodge
      -- returns only once it is actually hit (blitz_commit_hold goes false).
      if blitz_commit_hold(goal, state, info, now) then
        suicider_kill_handoff(goal, state, world, info, now, "charge", "blitz_hold")
        return
      end
      -- SWERVE_KILL_SKIP: no shell coming (<= max) -> straight to capture.
      if kill_swerve_skip(goal, state, world, info, now, "charge") then return end
      if BRAIN_DEBUG_MODE and BRAIN_LOG_SWERVE then
        print2(string.format(
          "SWERVE_ENTER t=%d site=charge tid=%s goal=(%d,%d) pill_nil=%s hp=%s own=%s in_tank=%s " ..
          "fired=%d in_flight=%d start_hp=%s",
          now, tostring(goal.target_id), pmx, pmy,
          tostring(pill == nil),
          tostring(pill and pill.health), tostring(pill and pill.owner),
          tostring(pill and pill.in_tank),
          bullets_fired, on_target_in_flight,
          tostring(goal._charge_start_hp)))
      end
      enter_swerve(goal, world, state, info, pmx, pmy, "kill")
      goal._swerve_pill_dead = (pill_hp <= 0)
      print(string.format(TAG .. " ATTACK: immediate swerve from charge (fired=%d in_flight=%d hp=%d kill_attempt=%s start_hp=%s)",
            bullets_fired, on_target_in_flight, pill_hp,
            tostring(goal._kill_attempt), tostring(goal._charge_start_hp)))
    end
    -- Flag-gated DEFENSIVE swerve during charge (CHARGE_SWERVE_ENABLED). Same
    -- conditions engage/shoot_pill use: ATTACK_CURVE_AFTER_HITS hits taken, OR
    -- the kill is locked (on-target in-flight shells already cover the pill's
    -- remaining HP). The pill-dead case is handled by the block above. Honors the
    -- one-time soak decision: don't peel off the last HP of a calm pill we chose
    -- to buck in and finish. The straight no-dodge rush lives in kill_hardline.
    -- An ammo-deprived decoy never peels off to dodge return fire: its whole
    -- job is to STAY on the pill drawing fire for the captain, so it keeps
    -- charging through the hits instead of defensive-swerving. The pill-dead
    -- swerve above (kill mode) still fires the moment the pill dies, so the
    -- dead-pill handoff (rush / capture / exit) runs exactly as normal.
    -- A pill_suicider is excluded on the same line as the ammo-deprived decoy,
    -- and for the same reason: its job is to stay on the pill. It charges
    -- through the return fire instead of peeling off. (The pill-DEAD case above
    -- returns before this block for a suicider — it hands straight to
    -- capture_pill, so a suicider never swerves for any reason at all.)
    -- Debug-only: log the skip when this WOULD have swerved. Deliberately
    -- re-derives the two triggers instead of moving the suicider test inside the
    -- block, so commit_soak_finish (a one-time committing side effect) keeps
    -- being skipped for suiciders exactly as before.
    -- (single-line condition on purpose: lua_strip's --strip-block only removes
    -- the FIRST line of an `if BRAIN_DEBUG_MODE` header, so a wrapped condition
    -- would leave dangling `and ...` lines in opt/.)
    if BRAIN_DEBUG_MODE and state.is_pill_suicider and C.CHARGE_SWERVE_ENABLED and pill and (pill.health or 0) > 0 and not state.ammo_deprived and ((goal._charge_hits_total or 0) >= (C.ATTACK_CURVE_AFTER_HITS or 3) or (goal._kill_attempt and (goal._on_target_in_flight or 0) >= (pill.health or 0))) then
      print2(string.format(
        "SWERVE_SKIP t=%d site=charge_defensive reason=pill_suicider hits=%s kill_attempt=%s hp=%s",
        now, tostring(goal._charge_hits_total), tostring(goal._kill_attempt),
        tostring(pill.health)))
    end
    if C.CHARGE_SWERVE_ENABLED and pill and (pill.health or 0) > 0
       and not state.ammo_deprived and not state.is_pill_suicider then
      local _soak_ok = commit_soak_finish(goal, state, info)
      local _tank_finish = _soak_ok and (pill.health or 0) <= (C.TANK_FINISH_MAX_HP or 3)
                           and (pill.anger or 0) <= (C.TANK_FINISH_MAX_ANGER or 0.25)
                           and not (goal._pt2 and goal._pt2.finish)  -- v2 finish: swerve stays on
      local _kill_locked = goal._kill_attempt and (goal._on_target_in_flight or 0) >= (pill.health or 0)
      local _hits_swerve = (goal._charge_hits_total or 0) >= (C.ATTACK_CURVE_AFTER_HITS or 3)
      -- "Blitz only when hit": an UNDAMAGED committed blitzer in a 3+ party holds
      -- its PROACTIVE kill-locked swerve -- falls through to the substate handler
      -- below, exactly like the suicider skip. The hits-taken swerve is NOT held
      -- (once _commit_hold is true we are undamaged, so _hits_swerve is 0 anyway),
      -- and neither is the pill-DEAD swerve above.
      local _commit_hold = blitz_commit_hold(goal, state, info, now)
      -- Kill-lock bypasses the soak: once the lethal shot is in flight the pill is
      -- as good as dead, so swerve even on a calm low-HP pill we'd otherwise soak.
      -- tank_finish still suppresses the purely-defensive (hits-taken) swerve.
      if (_kill_locked and not _commit_hold) or (_hits_swerve and not _tank_finish) then
        if BRAIN_DEBUG_MODE then print2(string.format("SWERVE_ENTER t=%d site=charge_defensive tid=%s goal=(%d,%d) hits_total=%s kill_locked=%s armour=%d pill_hp=%s", now, tostring(goal.target_id), pmx, pmy, tostring(goal._charge_hits_total), tostring(_kill_locked), info.armour or -1, tostring(pill and pill.health))) end
        enter_swerve(goal, world, state, info, pmx, pmy, "defensive")
        return
      end
    end
    -- Steering handles movement and transition to engage
    -- Fall through to draw
  end

  -- ══════════════════════════════════════════════════════════════════
  -- aim: stopped at standoff, turning to face pill, no shooting
  -- ══════════════════════════════════════════════════════════════════
  if goal.substate == "aim" then
    -- C.ALLY_READY_SKIP_WALLS: the ready ally left before we charged.
    if goal._ally_ready_go and require("ally_ready").lost(state, goal, now) then return end
    -- Check if aimed (steering sets _aim_locked when corr <= 1)
    if goal._aim_locked then
      compute_best_swerve_dir(goal, world, pmx, pmy, tmx, tmy)

      -- PT2_REPAIR_BLOCKER_FIRST (owner's yes, Nov 24): a damaged built
      -- blocker pill of this take is repaired to full before the first
      -- shot. The tank waits here, at the approach point, while the repair
      -- goes out or is on its way (quick_repair.lua first_hold); aim_tick
      -- is bumped so the aim timeout does not fire meanwhile.
      if require("quick_repair").first_hold(state, world, info, now, goal) then
        goal.aim_tick = now
        -- HAUL_SPLIT_AIM_HOLD_EARLIER: holding = an earlier take step.
        if C.HAUL_SPLIT_AIM_HOLD_EARLIER then require("goals").aim_hold_mark(goal, "repair", now, pill, info) end
        return
      end

      -- Anger cool-down gate: don't commit to the take while the pill
      -- is still hot. We wait in aim until anger drops to <= 0.65.
      -- aim_tick is bumped each waiting tick so the 3-second aim
      -- timeout doesn't fire while we're just waiting on the cool-down.
      local anger = (pill and pill.anger) or 0
      -- ONLY change over the original cool-down gate: the moment the pill is
      -- calm enough that we'd open a hardline rush (anger at/below the rush
      -- threshold), switch straight to the dedicated kill_hardline take
      -- instead of continuing the normal aim path.
      if pill and (pill.health or 0) == 1 and not goal._charge_now_careful
         and info.armour >= (C.ATTACK_RUSH_MIN_ARMOUR or 5)
         and anger <= (C.ATTACK_RUSH_MAX_ANGER or 0.34)
         and U.rdist(bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8), pmx, pmy) <= (C.HARDLINE_ENGAGE_RANGE or 10) then
        goal.substate    = "kill_hardline"
        goal._kill_rush  = true
        goal._aim_locked = nil
        if BRAIN_DEBUG_MODE then print(string.format(TAG .. " KILL-HARDLINE (aim, calm): pill@(%d,%d) hp=1 armour=%d anger=%.2f", pmx, pmy, info.armour, anger)) end
        return
      end
      -- CHARGE NOW: no wait for the pill to cool. Pill take v2's finish
      -- (PT2_FINISH_NO_COVER_MAX_ANGER) picked this spot for a 1-health
      -- pill at up to that anger: no wait either.
      -- PT2_AIM_COOL_BY_BLOCKERS: standing blockers of this take cut the
      -- wait (M.aim_cool_hold); the hold's start ends when the hold ends.
      local _cool_hold = anger > 0.65 and not goal._charge_now and not goal._ally_ready_go and not (goal._pt2 and goal._pt2.finish)
      if _cool_hold and C.PT2_AIM_COOL_BY_BLOCKERS then
        _cool_hold = M.aim_cool_hold(goal, world, anger, now)
      end
      if not _cool_hold and goal._aim_cool then goal._aim_cool.tick = nil end
      if _cool_hold then
        goal.aim_tick = now
        -- HAUL_SPLIT_AIM_HOLD_EARLIER: holding = an earlier take step.
        if C.HAUL_SPLIT_AIM_HOLD_EARLIER then require("goals").aim_hold_mark(goal, "anger", now, pill, info) end
      else
      -- HAUL_SPLIT_AIM_HOLD_EARLIER: the hold is over, aim goes on.
      if goal._aim_hold then require("goals").aim_hold_mark(goal, nil, now, pill, info) end

      -- Check for trees between tank and crosshairs (pill direction).
      -- Skip detree entirely for shielded pill takes — the shield scan
      -- already picked an aim corner with a clear shot through the
      -- chosen angle, so any trees on the pill-center line aren't on
      -- our actual firing path. Burning shells to clear them just
      -- wastes ammo and time before we can take the corner shot.
      -- Also skip for a 2+ tank blitz: the overwhelm charge doesn't need a
      -- pre-cleared lane (solo would bother; with an ally it's wasted time).
      local trees = (goal._is_ppt or blitz_2plus) and 0
                    or forest_tiles_on_path(tmx, tmy, pmx, pmy)
      if trees > 0 then
        goal.substate = "detree"
        goal._aim_locked = nil
        goal._detree_shells_at_start = info.shells  -- baseline for actual shots fired
        goal._detree_shots_needed = trees
        print(string.format(TAG .. " ATTACK: aimed, clearing %d trees", trees))
      elseif goal._is_ppt and goal._shield_scan and not (goal._pt2 and goal._pt2.finish) then
        -- (A pill take v2 finish has no wall to line up behind, so it takes
        -- the charge below: a fast drive in, then engage with the swerve.)
        -- Shielded: skip the aggressive charge — move carefully into
        -- range, re-aim precisely, then shoot.
        goal.substate = "in_range_position"
        goal._aim_locked = nil
        -- PT2_FAST_SETUP (Andrew's spec, Nov 18): a v2 take that qualifies
        -- drives onto the standoff already aimed (fast_setup.lua).
        if C.PT2_FAST_SETUP then
          goal._fs = require("fast_setup").plan_for_goal(state, goal, info, world, now,
                                                         shot_path_obstacle_count)
          if fs_body_fit_replan(state, goal, pmx, pmy, now) then return end
        end
        print(TAG .. " ATTACK: shielded aimed, moving into firing range")
      else
        -- Demote-on-missing-scan: if we were PPT but lost the shield
        -- scan (sanity replan / partial re-plan), drop PPT and run the
        -- non-PPT charge → engage path from where we are now (already
        -- at or near the PPT standoff = ~7 tiles, well inside the
        -- non-PPT 7.4-tile range, so charge typically completes in
        -- one tick).
        if goal._is_ppt and not goal._shield_scan then
          goal._is_ppt = false
          print(TAG .. " ATTACK: PPT had no shield_scan at aim — demoting to non-PPT charge")
        end
        local unsafe = armour_unsafe_for_pill_take(info, pill and pill.health, blitz_2plus, goal)
        if unsafe then
          clear_attack_goal(state, "abort@charge_entry — " .. unsafe)
          return
        end
        -- PT2_START_BUILDER_SAFE: no charge while the take's fire would
        -- kill the builder out on a take wall; stay in aim, ask next tick.
        if require("pt2_attack").builder_fire_hold(state, goal, world, info, now) then
          return
        end
        goal.substate = "charge"
        goal._aim_locked = nil
        goal._charge_braking = nil
        print(TAG .. " ATTACK: aimed, charging to standoff")
      end
      end  -- anger gate
    -- Abort if can't aim within 3 seconds
    elseif goal.aim_tick and (now - goal.aim_tick) > 150 then
      print(TAG .. " ATTACK: aim timeout, aborting")
      clear_attack_goal(state, "aim timeout (>150t)")
    end
    -- Fall through to draw
  end

  -- ══════════════════════════════════════════════════════════════════
  -- detree: shoot trees between tank and pill until clear
  -- ══════════════════════════════════════════════════════════════════
  if goal.substate == "detree" then
    -- Tree recount is display-only: the substate advances on `fired`/`needed`
    -- below, and the only reader of trees_left is the stripped viz.text.  The
    -- walk (a U.line_walk with a per-tile closure) is therefore debug-only, and
    -- its do_viz argument was already BRAIN_DEBUG_MODE.
    local trees_left = 0
    if BRAIN_DEBUG_MODE then
      trees_left = forest_tiles_on_path(tmx, tmy, pmx, pmy, true)
    end
    local needed = goal._detree_shots_needed or 0
    -- Count actual shots fired by tracking shell count drops
    local fired = (goal._detree_shells_at_start or info.shells) - info.shells
    -- HUD: detree progress above the tank
    if BRAIN_DEBUG_MODE and viz.is_on("detree_progress") then
      viz.text("detree_progress", tmx + 0.5, tmy - 1.2,
        string.format("DETREE %d/%d (left=%d)", fired, needed, trees_left),
        "center", 255, 255, 100, 255)
    end
    if fired >= needed or fired >= 6 then
      if goal._is_ppt then
        goal.substate = "in_range_position"
        print(string.format(TAG .. " ATTACK: PPT detree done (shots=%d/%d), moving into range",
              fired, needed))
      else
        local unsafe = armour_unsafe_for_pill_take(info, pill and pill.health, blitz_2plus, goal)
        if unsafe then
          clear_attack_goal(state, "abort@charge_entry — " .. unsafe)
          return
        end
        -- A blitz SOLDIER (committed to a commander, no GO yet) must rally in
        -- blitz_wait after clearing its lane — the overwhelm has to be
        -- simultaneous, so it waits for the commander's GO rather than charging
        -- in alone while the captain is still settling at its standoff.
        if goal._blitz and state.squad_cmdr and not goal._blitz_committed then
          goal.substate = "blitz_wait"
          goal._blitz_ready_since = nil
          print(string.format(TAG .. " ATTACK: detree done (shots=%d/%d), rally in blitz_wait for GO",
                fired, needed))
        else
          goal.substate = "charge"
          goal._charge_braking = nil
          print(string.format(TAG .. " ATTACK: detree done (shots=%d/%d), charging",
                fired, needed))
        end
      end
    end
    -- Steering handles shooting; fall through to draw
  end

  -- ══════════════════════════════════════════════════════════════════
  -- in_range_position (PPT): creep to the standoff at the same speed
  -- the approach uses, hold to the same dist+spd tolerance, no firing.
  -- Steering owns the actual movement; attack.lua just decides when to
  -- transition out.
  -- ══════════════════════════════════════════════════════════════════
  if goal.substate == "in_range_position" then
    -- PT2_FAST_SETUP: the setup run owns the tick while goal._fs is set
    -- (fast_setup.lua); it returns false when it hands back to this code.
    if goal._fs and require("fast_setup").attack_tick(state, goal, info, world, now,
                                                      shot_path_obstacle_count) then
      -- handled
    elseif goal._fs_blocked then
      -- PT2_FAST_SETUP_BLOCKED_REPLAN: the run stopped off its standoff and
      -- the shot from there misses (fast_setup.attack_tick): the standoff
      -- is out of reach, so ban this angle and plan again.
      local fb = goal._fs_blocked
      goal._fs_blocked = nil
      local sofx, sofy = goal.standoff_fx or -1, goal.standoff_fy or -1
      local abandon, bucket, tries = blocked_line_replan(state, goal, pmx, pmy, now)
      print2(string.format("PT2_FAST_SETUP_BLOCKED t=%d pill=(%d,%d) so=(%.2f,%.2f) err_wu=%d tank=(%d,%d) ban=%s replans=%d -> %s",
        now, pmx, pmy, sofx, sofy, fb.err, info.tankx, info.tanky,
        tostring(bucket), tries, abandon and "give up" or "plan again"))
      if abandon then
        clear_attack_goal(state, "fast setup: standoff out of reach")
      end
      return
    elseif not goal.standoff_mx then
      goal.substate = "plan_position"
      goal.scan_spots = nil
      goal._shield_scan = nil
      goal._shield_scan_pending = nil
      goal._plan_show_tick = nil
      goal._plan_logged = nil
      print(TAG .. " ATTACK: in_range_position has no standoff, replanning")
    else
      local sfx = goal.standoff_fx or (goal.standoff_mx + 0.5)
      local sfy = goal.standoff_fy or (goal.standoff_my + 0.5)
      -- Round-to-nearest (not truncate) so this matches steering's
      -- in_range_position quantization (steering.lua:914-915). Truncating
      -- here while steering rounds caused a 1-wu discrepancy on sub-wu
      -- standoffs (attack viz showed dist=17/16 while steering showed
      -- sdist=16 in the same tick).
      local swx = math.floor(sfx * 256 + 0.5)
      local swy = math.floor(sfy * 256 + 0.5)
      local sdist = U.wdist(info.tankx, info.tanky, swx, swy)

      -- Two-bot collision recovery: if we make no progress closing
      -- the gap for ~10s (most often because an ally is parked in our
      -- creep path), give up THIS attack_pill goal and let pick_goal
      -- choose another target. clear_attack_goal sets goal.kind="none"
      -- which the next tick's selector treats as a clean slate.
      -- Mirrors APPROACH_GIVE_UP_TICKS so the in_range creep gets the
      -- same patient timeout the approach substate just before it does.
      local IN_RANGE_GIVE_UP_TICKS = 500
      if goal._in_range_last_progress == nil then
        goal._in_range_last_progress = now
        goal._in_range_last_dist     = sdist
      elseif sdist < (goal._in_range_last_dist or sdist) - 4 then
        goal._in_range_last_progress = now
        goal._in_range_last_dist     = sdist
      elseif (now - goal._in_range_last_progress) > IN_RANGE_GIVE_UP_TICKS then
        print(string.format(TAG ..
          " ATTACK: in_range stalled (no progress in %d ticks, sdist=%d) — abandoning attack_pill",
          IN_RANGE_GIVE_UP_TICKS, sdist))
        clear_attack_goal(state, "in_range_position stalled")
        return
      end
      -- EXPERIMENT: use 16 wu for ALL takes, including 3-blocker. The
      -- old rule tightened to 8 wu when 3+ blockers were in play, on the
      -- theory that the gun-line geometry is more sensitive there. In
      -- practice the tighter window stalled the transition more than it
      -- helped accuracy.
      -- Revert by restoring this line:
      --   local DIST_TOL = (n_blockers >= 3) and 8 or 16
      -- with n_blockers sourced from goal._shield_scan.best.blockers_count.
      local n_blockers = (goal._shield_scan and goal._shield_scan.best
                          and goal._shield_scan.best.blockers_count) or 0
      local DIST_TOL = 12
      local SPEED_TOL = 4
      -- Mirror to a goal field so steering can match the brake
      -- threshold to the same tolerance — without this, steering
      -- brakes at the default 16 wu and a 3-blocker take with
      -- tol=8 will stall just outside the transition window.
      goal._in_range_dist_tol = DIST_TOL

      if BRAIN_DEBUG_MODE and viz.is_on("approach_dist") then
        local twx = info.tankx / 256.0
        local twy = info.tanky / 256.0
        local dist_ok  = sdist <= DIST_TOL
        local speed_ok = info.speed <= SPEED_TOL
        local dr, dg, db = dist_ok  and 100 or 255, dist_ok  and 255 or 100, 100
        local sr, sg, sb = speed_ok and 100 or 255, speed_ok and 255 or 100, 100
        viz.text("approach_dist", twx + 1.0, twy - 1.0,
          string.format("dist=%.0f/%d", sdist, DIST_TOL),
          "topleft", dr, dg, db, 255)
        viz.text("approach_dist", twx + 1.0, twy - 0.4,
          string.format("spd=%.0f/%d", info.speed, SPEED_TOL),
          "topleft", sr, sg, sb, 255)
      end

      -- C.ALLY_READY_FAST_IN: an ally is ready and a shot from where the tank
      -- stops hits the pill: stop here, aim and fire.
      local ar_idx, ar_wx, ar_wy
      if sdist > DIST_TOL and C.ALLY_READY_FAST_IN and not goal._fs then
        ar_idx, ar_wx, ar_wy = require("ally_ready").fire_from_here(state, goal, world, info,
          pmx, pmy, clear_aim_from_world, function(i)
            local tcap = (C.TERRAIN_SPEED and C.TERRAIN_SPEED[U.ttype(tmx, tmy)]) or 16
            local x, y = cpf.predict_stop(i.tankx, i.tanky, i.tank_angle or i.direction, (i.speed or 0) / 4, tcap)
            return x or i.tankx, y or i.tanky
          end, function(ox, oy, wx, wy)
            local path = cpf.simulate_shot_angle(ox, oy, U.aim_at_f(ox, oy, wx, wy),
                                                 cpf.SHOT_TANK, C.GUNSIGHT_MAX)
            for _, t in ipairs(path or {}) do
              if t.mx == pmx and t.my == pmy then return true end
            end
            return false
          end)
      end
      if ar_idx then
        set_goal_aim(goal, pmx, pmy, ar_idx, ar_wx, ar_wy)
        goal.substate        = "in_range_aim"
        goal.aim_tick        = now
        goal._aim_locked     = nil
        goal._pre_aim_locked = nil
        goal._in_range_last_progress = nil
        goal._in_range_last_dist     = nil
        print2(string.format("ALLY_READY_FIRE_HERE t=%d pill=#%s aim=%s tank=(%d,%d) spd=%d left=%d",
          now, tostring(goal.target_id), shield.AIM_NAMES[ar_idx] or "?", info.tankx, info.tanky, info.speed or 0, sdist))
      elseif sdist <= DIST_TOL and
         effectively_stopped(state, info, now, SPEED_TOL, 5, "in_range_position") then
        -- Compute the pre-aim point: the chosen corner overshot LATERALLY —
        -- perpendicular to our line of sight, on the side away from the pill
        -- center — by PRE_OVERSHOOT_BRADS of arc at the actual distance.
        -- The idea: settle the gun slightly PAST the corner first, then
        -- refine inward, so the final approach always turns the same
        -- direction and never has to creep across the lock threshold while
        -- the finetune sim samples trajectories.
        --
        -- Angle-space on purpose. The old form offset the corner 3 game-px
        -- "outside the tile" per AXIS, which fails both ways: the component
        -- along the line of sight (depth) barely moves the BEARING, and the
        -- lateral 3px is smaller than the 1-brad lock tolerance (~2.8px at a
        -- 7-tile standoff) — so the settled gunsight never visibly left the
        -- pill and the overshoot was a no-op. Sizing the offset in brads
        -- keeps it meaningful at any range. Center aims stay un-offset.
        local PRE_OVERSHOOT_BRADS = 2.5   -- > the 1-brad lock tolerance
        local tfx, tfy = info.tankx / 256.0, info.tanky / 256.0
        local cxp, cyp = goal.aim_mx, goal.aim_my       -- chosen corner (float)
        local ddx, ddy = cxp - tfx, cyp - tfy
        local dlen = math.sqrt(ddx * ddx + ddy * ddy)
        goal.aim_pre_mx = cxp
        goal.aim_pre_my = cyp
        if dlen > 0.01 then
          local perp_x, perp_y = -ddy / dlen, ddx / dlen  -- perpendicular to LOS
          -- Side: away from the pill center (sign of the corner's lateral
          -- displacement). ~0 = center aim / corner dead ahead: no offset.
          local side = (cxp - (pmx + 0.5)) * perp_x + (cyp - (pmy + 0.5)) * perp_y
          if math.abs(side) > 1e-6 then
            if side < 0 then perp_x, perp_y = -perp_x, -perp_y end
            local overshoot = dlen * (PRE_OVERSHOOT_BRADS * 2.0 * math.pi / 256.0)
            goal.aim_pre_mx = cxp + perp_x * overshoot
            goal.aim_pre_my = cyp + perp_y * overshoot
          end
        end

        goal.substate        = "in_range_aim_pre"
        goal.aim_tick        = now
        goal._aim_locked     = nil
        goal._pre_aim_locked = nil
        goal._in_range_last_progress = nil
        goal._in_range_last_dist     = nil
        print(string.format(TAG ..
          " ATTACK: PPT in range (%.2f,%.2f) sdist=%d spd=%d, pre-aiming to (%.3f,%.3f)",
          sfx, sfy, sdist, info.speed, goal.aim_pre_mx, goal.aim_pre_my))
      end
    end
    -- Fall through to draw
  end

  -- ══════════════════════════════════════════════════════════════════
  -- in_range_aim_pre (PPT): turn to a coarse pre-aim point — the chosen
  -- corner overshot ~2.5 brads LATERALLY past the pill's side (or the
  -- center itself, if the chosen aim was center; no offset then).
  -- Same lock condition as in_range_aim — once corr <= 1, hand off
  -- to in_range_aim for the final corner aim. No trajectory check
  -- here; that lives in in_range_aim_finetune.
  -- ══════════════════════════════════════════════════════════════════
  if goal.substate == "in_range_aim_pre" then
    -- pre-aim is "I'm pointed at the correct SIDE of the pillbox to
    -- begin fine aiming" — it uses its own _pre_aim_locked flag
    -- (set by steering when corr <= 1 of aim_pre_mx/my). The next
    -- substate (in_range_aim) needs its own fresh _aim_locked, so
    -- we explicitly null both here on transition.
    if goal._pre_aim_locked then
      goal.substate        = "in_range_aim"
      goal.aim_tick        = now
      goal._pre_aim_locked = nil
      goal._aim_locked     = nil
      print(TAG .. " ATTACK: pre-aim locked, refining to chosen corner")
    elseif goal.aim_tick and (now - goal.aim_tick) > 150 then
      print(TAG .. " ATTACK: shielded in_range_aim_pre timeout, aborting")
      clear_attack_goal(state, "in_range_aim_pre timeout (>150t)")
    end
    -- Fall through to draw
  end

  -- ══════════════════════════════════════════════════════════════════
  -- in_range_aim (PPT): turn to face the chosen aim point exactly.
  -- Steering does the turning; once aim is locked we simulate the
  -- actual shell trajectory (using info.tank_angle = float, bit-
  -- exact with engine) and verify the pill tile is hit.
  --   - hit  → shoot_pill
  --   - miss → fall back to aiming at pill CENTER and try again
  --   - miss while already aimed at center → abort the pill take
  --     (something changed since plan-time: pill moved, blocker
  --     appeared, range insufficient, etc.)
  -- ══════════════════════════════════════════════════════════════════
  if goal.substate == "in_range_aim" then
    -- Phase 1: turn to the chosen aim point (corner from the shield
    -- scan). Pure trig in steering — no trajectory simulation here.
    -- Hands off to in_range_aim_finetune the moment steering
    -- reports the corner is locked (corr <= 1).
    if goal._aim_locked then
      goal.substate        = "in_range_aim_finetune"
      goal._finetune_start = now
      goal._finetune_taps  = 0
      goal._finetune_reached_tap = nil  -- tap# when the shot first reaches the pill
      print(TAG .. " ATTACK: aim locked, entering in_range_aim_finetune (sim-verify)")
    elseif goal.aim_tick and (now - goal.aim_tick) > 150 then
      print(TAG .. " ATTACK: shielded in_range_aim timeout, aborting")
      clear_attack_goal(state, "in_range_aim timeout (>150t)")
    end
    -- Fall through to draw
  end

  -- ══════════════════════════════════════════════════════════════════
  -- in_range_aim_finetune (PPT): per-tick trajectory verify.
  --   Success: cpf.simulate_shot_angle(info.tank_angle) — using the
  --     FLOAT tank angle for bit-exact match to the engine's actual
  --     shell flight — produces a tile path that includes the pill
  --     tile. May succeed immediately on the first tick (no tap
  --     needed) if the corner aim already lines up. Otherwise
  --     steering taps 1 brad/tick toward the pill center until the
  --     sim crosses the pill.
  --   Cap: FINETUNE_MAX_TAPS taps OR FINETUNE_TIMEOUT ticks without
  --     a hit → abort the take. We won't fire on a verified miss;
  --     if the geometry won't converge after a fair attempt the
  --     plan is wrong and goal-selector should re-pick.
  -- ══════════════════════════════════════════════════════════════════
  if goal.substate == "in_range_aim_finetune" then
    -- 24 (was 16): _finetune_taps counts every brain tick in finetune,
    -- including the forced-idle ticks from steering's 3-emit/1-idle
    -- burst cap. 24 brain ticks ≈ 18 actual nudges, restoring the
    -- pre-cap budget of ~12+ effective taps for stubborn geometries.
    local FINETUNE_MAX_TAPS = 24
    local FINETUNE_TIMEOUT  = 100  -- ~2 s @ 50 Hz
    local angle_f = info.tank_angle or info.direction
    local path = cpf.simulate_shot_angle(info.tankx, info.tanky, angle_f,
                                         cpf.SHOT_TANK, info.gunrange or 14)
    local on_pill = false
    if path then
      for _, t in ipairs(path) do
        if t.mx == pmx and t.my == pmy then on_pill = true; break end
      end
    end
    -- Reaching the pill isn't sufficient: if the SAME path crosses a live
    -- pillbox/base BEFORE the pill, shoot_pill's obstacle check just hard-aborts
    -- the take (e.g. friendly pill #6 one tile off the lane). So don't fire on
    -- the first reaching angle — keep tapping toward center until the shot BOTH
    -- reaches the pill AND is clear of a hard blocker (same math.huge test
    -- shoot_pill uses), letting a couple more brad of turn-in thread past it.
    local _fine_obs = shot_path_obstacle_count(info, goal, world)
    local _fine_clear = (_fine_obs ~= math.huge)
    goal._finetune_path    = path        -- viz reads these
    goal._finetune_on_pill = on_pill
    -- Steering's tap gate reads this too: it must KEEP tapping toward the
    -- centre while the shot reaches the pill but a blocker is still on the
    -- lane. It used to stop the moment on_pill went true — with the lane
    -- blocked that froze the heading, made the +N turn-in bound below
    -- unreachable (the tap counter only advanced while on_pill was false),
    -- and the take sat motionless until FINETUNE_TIMEOUT (par2 bot3
    -- t=21684: pill #8 with friendly #4 grazing the lane; the clear lane
    -- was ~1 brad further clockwise, exactly where the next taps would
    -- have swept).
    goal._finetune_clear   = _fine_clear
    -- Bound the "turn in for clearance" search: once the shot first REACHES the
    -- pill, allow only CLEAR_TURN_IN_TAPS more taps (a few brad of extra turn-in)
    -- to also clear a grazed blocker. If it can't clear in that small window the
    -- lane is genuinely pinched — give up rather than turning arbitrarily far off
    -- the corner chasing a lane that isn't there. 6 (was 4): the counter now
    -- advances while blocked (see above), and at the /8 ramp with the 3-burst
    -- cap 6 ticks is ~1.5-2.5 brads of real turn — enough to thread a grazed
    -- corner, still far too little to wander off the pill.
    local CLEAR_TURN_IN_TAPS = 6
    if on_pill and not goal._finetune_reached_tap then
      goal._finetune_reached_tap = goal._finetune_taps or 0
    end
    -- Turn-in limit. Knob off: every tick since the shot first reached the
    -- pill counts. Knob on (C.CLEAR_TURN_TAP_PROGRESS): a tick that brings the
    -- gun closer to the nearest clear angle than ever before in this finetune
    -- does not count, with a hard cap of 2 x CLEAR_TURN_IN_TAPS ticks. Steering
    -- then turns toward that clear angle (goal._finetune_lane_dir), not the
    -- pill centre, so a tap that jumps past a narrow lane turns back to it.
    local _ti_extra = (on_pill and goal._finetune_reached_tap)
                      and ((goal._finetune_taps or 0) - goal._finetune_reached_tap) or 0
    local _ti_give_up = on_pill and goal._finetune_reached_tap
                        and _ti_extra >= CLEAR_TURN_IN_TAPS
    goal._finetune_lane_dir = nil
    if C.CLEAR_TURN_TAP_PROGRESS and on_pill and not _fine_clear
       and goal._finetune_reached_tap then
      local lane_dir, lane_err = M.finetune_lane_target(info, goal, world, angle_f)
      goal._finetune_lane_dir = lane_dir
      local _ti_raw
      _ti_extra, _ti_raw, _ti_give_up = require("aim_lane").turn_in_step(
        goal, goal._finetune_taps or 0, lane_err, CLEAR_TURN_IN_TAPS)
      print2(string.format("FINETUNE_LANE t=%d pill=(%d,%d) angle=%.3f lane=%s err=%s counted=%d raw=%d cap=%d give_up=%s",
        now, pmx, pmy, angle_f, lane_dir and string.format("%.3f", lane_dir) or "none",
        lane_err and string.format("%.3f", lane_err) or "none",
        _ti_extra, _ti_raw, 2 * CLEAR_TURN_IN_TAPS, tostring(_ti_give_up)))
    end

    if on_pill and _fine_clear
       and require("pt2_attack").builder_fire_hold(state, goal, world, info, now) then
      -- PT2_START_BUILDER_SAFE: the builder is out on a take wall and the
      -- take's fire would get him killed (a pill shell on his trip). Hold
      -- the verified aim; ask again next tick. The finetune clock waits too.
      goal._finetune_start = (goal._finetune_start or now) + 1
    elseif on_pill and _fine_clear then
      -- Lock the verified angle as the new aim point so shoot_pill's
      -- corner-correction tap (steering.lua's shoot_pill block) doesn't
      -- pull the angle back toward the original shield-scan corner —
      -- finetune just spent N taps drifting AWAY from that corner to
      -- satisfy the sim, and reverting would immediately invalidate
      -- the verified hit. Project ~16 tiles along the current angle so
      -- shoot_pill's `aim_at_f(tank → aim)` returns essentially the
      -- current direction; corr stays near 0, no further tapping.
      local far_t = 16.0
      local rad   = angle_f * (3.14159265358979323846 / 128.0)
      goal.aim_mx = info.tankx / 256.0 + math.sin(rad) * far_t
      goal.aim_my = info.tanky / 256.0 - math.cos(rad) * far_t
      goal.substate          = "shoot_pill"
      goal._shoot_armour     = info.armour
      goal._shoot_shells     = info.shells
      goal._shoot_hits_total = 0
      goal._shoot_start_tick = now
      goal._shoot_reach_checked = nil  -- re-run the "reach pill" test on the first shoot_pill tick
      -- First steering tick of shoot_pill is forced idle for the same
      -- reason finetune's first tick is: the previous substate may have
      -- been holding a turn key, so the engine's firstLeft/firstRight
      -- ramp counter is unknown. One blank tick guarantees the next
      -- emitted tap starts at /8 instead of full speed (its first
      -- engine tick is the visible-nudge multiple of /8, see
      -- steering.lua's 3-tier turn note).
      goal._shoot_first_steer = true
      print(string.format(TAG ..
        " ATTACK: finetune verified (angle %.2f, %d taps) — opening fire",
        angle_f, goal._finetune_taps or 0))
    elseif _ti_give_up then
      -- Reached the pill but the blocker is still on the lane after a few more
      -- brad of turn-in — the lane is pinched (e.g. friendly pill + own walls
      -- straddle it). Give up here rather than firing a blocked shot.
      local extra = _ti_extra
      print(string.format(TAG ..
        " ATTACK: reached pill but blocker won't clear after +%d turn-in taps (angle %.2f, pill@(%d,%d)) — aborting",
        extra, angle_f, pmx, pmy))
      clear_attack_goal(state, string.format(
        "turn-in clear failed: +%d/%d taps angle=%.2f pill@(%d,%d)",
        extra, CLEAR_TURN_IN_TAPS, angle_f, pmx, pmy))
    elseif (goal._finetune_taps or 0) >= FINETUNE_MAX_TAPS
       or (now - (goal._finetune_start or now)) > FINETUNE_TIMEOUT then
      local n_taps = goal._finetune_taps or 0
      local n_ticks = now - (goal._finetune_start or now)
      print(string.format(TAG ..
        " ATTACK: finetune couldn't line up after %d taps / %d ticks (angle %.2f, pill@(%d,%d)) — aborting pill take",
        n_taps, n_ticks, angle_f, pmx, pmy))
      clear_attack_goal(state, string.format(
        "finetune timeout: taps=%d/%d ticks=%d/%d angle=%.2f pill@(%d,%d)",
        n_taps, FINETUNE_MAX_TAPS, n_ticks, FINETUNE_TIMEOUT,
        angle_f, pmx, pmy))
    end
    -- Else: steering keeps tapping toward the pill centre this tick (it taps
    -- whenever the shot is not yet reached-AND-clear).
    -- Fall through to draw
  end

  -- ══════════════════════════════════════════════════════════════════
  -- shoot_pill (PPT): park, hold aim, fire — same swerve heuristic as
  -- engage: ATTACK_CURVE_AFTER_HITS hits taken or pill killed.
  -- ══════════════════════════════════════════════════════════════════
  if goal.substate == "shoot_pill" then
    -- Blitz commander on the (slow) shielded PPT path: fire the squad GO the
    -- instant we actually start shooting from behind the shield — NOT back in
    -- blitz_wait. The PPT route (aim → in_range_aim_pre → in_range_aim →
    -- shoot_pill) is slow to reach in_range, so a blitz_wait GO sent the soldier
    -- charging long before the commander could support it. Idempotent: the
    -- overwhelm-charge path already set _blitz_go in commit_fire.
    if state.squad_role == "c" and goal._blitz and not goal._blitz_go then
      goal._blitz_go = true
      print2(string.format("BLITZ_GO t=%d (PPT commander entered shoot_pill) pill=%s", now, tostring(goal.target_id)))
    end
    if not goal._shoot_armour then goal._shoot_armour = info.armour end
    local hits_taken = (info.armour < goal._shoot_armour) and 1 or 0   -- count HITS, not armour points (see charge note)
    goal._shoot_armour = info.armour
    goal._shoot_hits_total = (goal._shoot_hits_total or 0) + hits_taken

    local pill_hp = pill and pill.health or 0

    -- The PPT path skips `charge`, so the shot accounting (set there) never
    -- initialized. Do it here so update_shot_accounting tracks on-target/in-flight
    -- shells for a PPT take too — without this, _on_target_in_flight stays nil,
    -- so the pill_shot_count viz never shows and the kill-locked swerve below
    -- can't fire (only the "pill actually dead" swerve does). A PPT take fires
    -- until the pill is dead, so it's a kill attempt.
    if not goal._attack_start_tick then
      goal._attack_start_tick = now
      goal._charge_start_hp   = pill_hp
      goal._bullets_needed    = math.min(10, pill_hp)
      goal._kill_attempt      = true
    end

    -- Shot-path obstacle check: live-update _bullets_needed and abort
    -- if path is blocked or ammo short. The "shot does not reach pill"
    -- test, however, only runs on the FIRST shoot_pill tick: finetune
    -- already verified the trajectory crosses the pill, and re-simulating
    -- it every tick is sensitive to sub-tile recoil drift / DDA rounding,
    -- so it false-aborts takes that are actually landing. Obstacle and
    -- ammo checks stay live (a pill/building moving into the lane, or
    -- running dry, are real per-tick problems).
    do
      local first_shoot_tick = not goal._shoot_reach_checked
      goal._shoot_reach_checked = true
      -- C.SHOOT_PILL_ABORT_FIX: a tree or wall our shells in flight will
      -- clear costs no more shots (goal._clear_hits, this tick's
      -- update_shot_accounting). raw_obs is the old count, for the log line.
      local obstacle_shots, obstacle_reason, reached, raw_obs = shot_path_obstacle_count(
        info, goal, world, nil, nil, nil, nil, nil,
        goal._clear_hits_tick == now and goal._clear_hits or nil)
      local total_needed = obstacle_shots + pill_hp
      -- Credit shells already in flight toward the pill: they've left inventory
      -- but haven't reduced pill_hp yet, so info.shells alone undercounts our
      -- effective ammo and false-aborts a take that's actively landing shots.
      local in_flight = goal._on_target_in_flight or 0
      local avail_shots = info.shells + in_flight
      -- C.SHOOT_PILL_ABORT_FIX: say so when the fix keeps a take the old
      -- count would have dropped (old count: every tree stops a shell).
      if C.SHOOT_PILL_ABORT_FIX and obstacle_shots ~= math.huge
         and avail_shots >= total_needed
         and info.shells + (goal._on_target_in_flight_raw or in_flight) < (raw_obs or obstacle_shots) + pill_hp
         and goal._abort_fix_logged ~= info.shells then
        goal._abort_fix_logged = info.shells   -- once per shell count, not every tick
        print2(string.format("SHOOT_PILL_ABORT_FIX_KEEP t=%d obstacles=%d (old %d) hp=%d have=%d inflight=%d (old %d) pill=(%d,%d)",
          now, obstacle_shots, raw_obs or obstacle_shots, pill_hp, info.shells,
          in_flight, goal._on_target_in_flight_raw or in_flight, pmx, pmy))
      end
      if obstacle_shots == math.huge then
        -- Blocked-line ladder (loss_b6 bot3 t=9483 is the charge-side twin).
        -- We are parked behind the shield at our engage spot, so a blocked line
        -- is a real answer — but only about THIS aim point. Step 1: try the
        -- pill's other corners/centre from here. A hit means re-lining the gun,
        -- which is the PPT aim path (in_range_aim -> finetune -> shoot_pill),
        -- not a plain aim swap: steering's shoot_pill only taps a few brad of
        -- correction, so it would never swing all the way onto a new corner.
        local ladder = try_reaim(state, goal, world, info.tankx, info.tanky,
                                 pmx, pmy, now, "SHOOT_PILL", obstacle_reason)
        if ladder == "ok" then
          print2(string.format("SHOOT_PILL_REAIM_RELINE t=%d pill=(%d,%d) -> in_range_aim aim=%s",
            now, pmx, pmy, shield.AIM_NAMES[goal.aim_idx or 1] or "?"))
          goal.substate             = "in_range_aim"
          goal.aim_tick             = now
          goal._aim_locked          = nil
          goal._pre_aim_locked      = nil
          goal._finetune_taps       = 0
          goal._finetune_start      = nil
          goal._finetune_reached_tap = nil
          goal._finetune_path       = nil
          goal._finetune_on_pill    = nil
          goal._shoot_reach_checked = nil
          goal._shoot_first_steer   = nil
          -- _shoot_progress_hp/_shoot_progress_tick deliberately survive: they
          -- are the 200-tick no-progress backstop, and resetting them on every
          -- re-aim would let a pill we can never actually hurt loop forever.
          return
        elseif ladder == "blocked" then
          -- Step 2: no aim point works from this spot — replan onto another one,
          -- and only abandon after SANITY_PILL_REPLANS_MAX spots have failed.
          local abandon, bucket, tries =
            blocked_line_replan(state, goal, pmx, pmy, now)
          if abandon then
            print(string.format(TAG .. " SHOOT_PILL: impassable obstacle — %s, no clear aim from %d spots, aborting", obstacle_reason, tries))
            print2(string.format("SHOOT_PILL_ABORT_OBSTACLE t=%d reason=%s pill=(%d,%d) after %d blocked spots",
              now, obstacle_reason, pmx, pmy, tries))
            clear_attack_goal(state, "shot path blocked: " .. obstacle_reason)
            return
          end
          print2(string.format("SHOOT_PILL_BLOCKED t=%d pill=(%d,%d) obstacle=%s tank=(%d,%d) banned=%s spots=%d -> replan",
            now, pmx, pmy, tostring(obstacle_reason),
            bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8),
            bucket and string.format("%d..%d", (bucket - 5) % 360, (bucket + 5) % 360) or "none",
            tries))
          return
        end
        -- ladder == "wait": we searched a moment ago and are letting the gun
        -- settle. Don't abort and don't feed math.huge into the ammo estimate —
        -- just leave _bullets_needed alone this tick. The 200-tick no-progress
        -- timeout below is the backstop.
        total_needed = goal._bullets_needed or pill_hp
      elseif not reached and first_shoot_tick then
        print(string.format(TAG .. " SHOOT_PILL: shot does not reach pill tile, aborting"))
        print2(string.format("SHOOT_PILL_ABORT_NOREACH pill=(%d,%d)", pmx, pmy))
        clear_attack_goal(state, "shot does not reach pill")
        return
      elseif avail_shots < total_needed and not blitz_2plus and C.SOLO_SHELL_ABORT
             and not (goal._charge_now and C.CHARGE_NOW_IGNORE_SAFETY) then
        -- 2+ blitz exemption (same as charge): the ally(ies) supply finishing
        -- shells, so our own magazine running short isn't a reason to bail.
        -- CHARGE NOW IGNORES SAFETY: no shell abort either. Nor does
        -- SOLO_SHELL_ABORT false (Virus horde).
        print(string.format(TAG .. " SHOOT_PILL: not enough shells (%d obstacles + %d hp = %d needed, have %d + %d in-flight = %d) — aborting",
          obstacle_shots, pill_hp, total_needed, info.shells, in_flight, avail_shots))
        print2(string.format("SHOOT_PILL_ABORT_SHELLS obstacles=%d hp=%d needed=%d have=%d inflight=%d avail=%d pill=(%d,%d)",
          obstacle_shots, pill_hp, total_needed, info.shells, in_flight, avail_shots, pmx, pmy))
        require("orders").note_short_take(state, goal, total_needed, pill_hp)
        clear_attack_goal(state, "not enough shells to finish take")
        return
      end
      goal._bullets_needed = total_needed
    end

    -- No-progress timeout. shoot_pill has no built-in escape if the
    -- shells are silently missing (trajectory off, friendly LGM in
    -- the lane, pill picked up — all leave pill HP unchanged while
    -- we keep "firing"). Track the highest pill HP we've observed
    -- and the last tick HP went DOWN. If too long without progress,
    -- abort the take so the goal selector can re-plan from scratch.
    --
    -- Threshold: 200 ticks (~4 s @ 50 Hz). Reload is ~0.5 s so we
    -- expect ~8 shells fired in that window — none landing means
    -- something's actually wrong, not just bad luck.
    local SHOOT_NO_PROGRESS_TICKS = 200
    if not goal._shoot_progress_hp then
      goal._shoot_progress_hp   = pill_hp
      goal._shoot_progress_tick = now
      goal._shoot_initial_hp    = pill_hp  -- baseline for the kill bar
    elseif pill_hp < goal._shoot_progress_hp then
      goal._shoot_progress_hp   = pill_hp
      goal._shoot_progress_tick = now
    elseif (now - (goal._shoot_progress_tick or now)) > SHOOT_NO_PROGRESS_TICKS
       and pill_hp > 0 then
      print(string.format(TAG ..
        " ATTACK: shoot_pill no progress for %d ticks (pill_hp=%d) — aborting take",
        now - (goal._shoot_progress_tick or now), pill_hp))
      clear_attack_goal(state, string.format("shoot_pill no progress %dt (hp=%d)",
        now - (goal._shoot_progress_tick or now), pill_hp))
      -- clear_attack_goal mutates state.goal in place (wipes all
      -- non-core fields, sets kind="none"). The local `goal` here
      -- aliases the same table, so downstream reads like
      -- `goal._shoot_hits_total >= C.ATTACK_CURVE_AFTER_HITS` would
      -- compare nil and crash. Bail out of the substate handler
      -- immediately — the goal selector will pick a fresh goal next
      -- tick. (Brain crash on May 1: this exact path, line 2461 of
      -- 1c528b1.)
      return
    end

    -- HUD: live progress toward each of the three exit triggers.
    -- Bar fills as we approach the exit (kill / swerve-from-hits / abort).
    if BRAIN_DEBUG_MODE and viz.is_on("hud_shoot_pill_progress") then
      local function bar(frac)
        if frac < 0 then frac = 0 elseif frac > 1 then frac = 1 end
        local n = math.floor(frac * 10 + 0.5)
        return string.rep("#", n) .. string.rep("-", 10 - n)
      end
      local init_hp     = goal._shoot_initial_hp or pill_hp
      local hits_total  = goal._shoot_hits_total or 0
      local curve_after = C.ATTACK_CURVE_AFTER_HITS or 1
      local stale_ticks = now - (goal._shoot_progress_tick or now)
      local kill_frac   = (init_hp > 0) and (1.0 - pill_hp / init_hp) or 1.0

      viz.hud_text("hud_shoot_pill_progress", 10, 210,
        "PPT shoot_pill exits:", "topleft", 255, 220, 100, 255)
      viz.hud_text("hud_shoot_pill_progress", 10, 225,
        string.format(" kill   [%s] hp=%d/%d", bar(kill_frac), pill_hp, init_hp),
        "topleft", 100, 255, 100, 255)
      viz.hud_text("hud_shoot_pill_progress", 10, 240,
        string.format(" swerve [%s] hits=%d/%d",
          bar(hits_total / curve_after), hits_total, curve_after),
        "topleft", 255, 180, 80, 255)
      viz.hud_text("hud_shoot_pill_progress", 10, 255,
        string.format(" abort  [%s] %d/%d ticks since last hp drop",
          bar(stale_ticks / SHOOT_NO_PROGRESS_TICKS),
          stale_ticks, SHOOT_NO_PROGRESS_TICKS),
        "topleft", 255, 120, 120, 255)
    end

    local should_swerve = false
    local pill_dead     = false
    -- "Blitz only when hit": hold the proactive (kill-locked) swerve while an
    -- undamaged committed blitzer in a 3+ party. The pill-dead and hits-taken
    -- exits are not gated (see below). Falls through to the substate handler.
    local _commit_hold = blitz_commit_hold(goal, state, info, now)
    local on_target_in_flight = goal._on_target_in_flight or 0
    -- Tank-the-finish: honor the ONE-TIME soak decision committed at
    -- build_walls/charge (lazily committed here if this take skipped those).
    -- Soak only applies once the pill is at its last HP, AND only while the pill
    -- is CALM (anger <= TANK_FINISH_MAX_ANGER) — an angrier pill reloads fast, so
    -- don't stand in to finish it; let the kill-shot swerve below dodge instead.
    local soak_ok = commit_soak_finish(goal, state, info)
    local tank_finish = soak_ok and pill and (pill.health or 0) > 0
                        and (pill.health or 0) <= (C.TANK_FINISH_MAX_HP or 3)
                        and (pill.anger or 0) <= (C.TANK_FINISH_MAX_ANGER or 0.25)
                        and not (goal._pt2 and goal._pt2.finish)  -- v2 finish: swerve stays on
    if pill_hp <= 0 then
      -- Pill take v2 chain (HOLD): the next pill of the chain is shot from
      -- this same spot, so no swerve and no capture yet.
      if goal._pt2 and C.PILLTAKE_V2_EVALUATOR
         and require("pt2_attack").chain_next(state, goal, world, info, now) then
        return
      end
      -- Pill actually dead → kill swerve (rush to capture after).
      -- Pill-suicider: no swerve at all — run the post-kill capture handoff
      -- right here instead of after a swerve, then bail (goal is wiped).
      if state.is_pill_suicider then
        suicider_kill_handoff(goal, state, world, info, now, "shoot_pill_ppt")
        return
      end
      -- Blitz-only-when-hit: undamaged committed 3+ blitzer commits onto the
      -- corpse instead of peeling; the dodge returns once hit.
      if _commit_hold then
        suicider_kill_handoff(goal, state, world, info, now, "shoot_pill_ppt", "blitz_hold")
        return
      end
      -- SWERVE_KILL_SKIP: no shell coming (<= max) -> straight to capture.
      if kill_swerve_skip(goal, state, world, info, now, "shoot_pill_ppt") then return end
      should_swerve = true
      pill_dead     = true
    elseif goal._kill_attempt and on_target_in_flight >= pill_hp and not _commit_hold then
      -- Last sure shot fired: the in-flight shells whose simulated path actually
      -- reaches the pill already cover its remaining HP, so the kill is locked —
      -- curve away NOW instead of standing another tick under return fire. Stays
      -- a defensive swerve (pill not dead yet) so a diverging shell just re-engages.
      -- NOT gated by tank_finish: the soak only buys us standing time to FIRE the
      -- lethal shot — once it's in flight there's no reason to keep sitting, even
      -- on a calm low-HP pill. (Swerve as soon as the killing shot is away.)
      should_swerve = true
    elseif goal._shoot_hits_total >= C.ATTACK_CURVE_AFTER_HITS and not tank_finish then
      should_swerve = true
    end
    -- Pill-suicider: cancel every DEFENSIVE swerve (pill still alive — the
    -- kill-locked and hits-taken exits above). The pill-dead case never reaches
    -- here: it returned above through suicider_kill_handoff, because a suicider
    -- does not swerve in ANY situation — not even the rush-to-capture one.
    if should_swerve and not pill_dead and state.is_pill_suicider then
      should_swerve = false
      if BRAIN_DEBUG_MODE then print2(string.format("SWERVE_SKIP t=%d site=shoot_pill_ppt reason=pill_suicider hits=%s hp=%d", now, tostring(goal._shoot_hits_total), pill_hp)) end
    end
    -- Pill take v2 chain (HOLD): the spot is in the next pill's shadow only
    -- while the tank stays on it, so the kill-locked swerve is not made while
    -- a chain pill is still to come. Being hit still swerves.
    if should_swerve and not pill_dead and goal._pt2 and C.PILLTAKE_V2_EVALUATOR
       and goal._shoot_hits_total < C.ATTACK_CURVE_AFTER_HITS
       and require("pt2_attack").has_next(goal, world) then
      should_swerve = false
      print2(string.format("SWERVE_SKIP t=%d site=shoot_pill_ppt reason=pt2_chain_hold hp=%d", now, pill_hp))
    end

    if should_swerve then
      if BRAIN_DEBUG_MODE and BRAIN_LOG_SWERVE then
        print2(string.format(
          "SWERVE_ENTER t=%d site=shoot_pill_ppt tid=%s goal=(%d,%d) pill_nil=%s hp=%s own=%s in_tank=%s " ..
          "pill_dead_arg=%s hits=%s",
          now, tostring(goal.target_id), pmx, pmy,
          tostring(pill == nil),
          tostring(pill and pill.health), tostring(pill and pill.owner),
          tostring(pill and pill.in_tank),
          tostring(pill_dead), tostring(goal._shoot_hits_total)))
      end
      enter_swerve(goal, world, state, info, pmx, pmy,
                   pill_dead and "kill" or "defensive")
      print(string.format(TAG .. " ATTACK: PPT shoot_pill -> swerve (hits=%d hp=%d dead=%s)",
            goal._shoot_hits_total or 0, pill_hp, tostring(pill_dead)))
    end
    -- Steering handles braking, aim hold, and shooting; fall through to draw
  end

  -- ══════════════════════════════════════════════════════════════════
  -- engage: stationary, fire at pill
  -- ══════════════════════════════════════════════════════════════════
  if goal.substate == "engage" then
    -- Track armour to detect incoming hits
    if not goal._engage_armour then goal._engage_armour = info.armour end
    local hits_taken = (info.armour < goal._engage_armour) and 1 or 0   -- count HITS, not armour points (see charge note)
    goal._engage_armour = info.armour

    -- Track bullets fired since charge started
    local bullets_fired = (goal._charge_shells or info.shells) - info.shells
    local pill_hp = pill and pill.health or 0

    -- Keep firing until the pill is ACTUALLY dead (cyan 0/0) — don't swerve on
    -- the in-flight prediction, which stops a shot short if a shell diverges.
    local on_target_in_flight = goal._on_target_in_flight or 0
    if pill_hp <= 0 then
      -- Pill-suicider: no kill swerve — hand straight to capture_pill on the
      -- body we just made, then bail out (clear_attack_goal wiped `goal`).
      if state.is_pill_suicider then
        suicider_kill_handoff(goal, state, world, info, now, "engage")
        return
      end
      -- Blitz-only-when-hit: undamaged committed 3+ blitzer commits onto the
      -- corpse instead of peeling; the dodge returns once hit.
      if blitz_commit_hold(goal, state, info, now) then
        suicider_kill_handoff(goal, state, world, info, now, "engage", "blitz_hold")
        return
      end
      -- SWERVE_KILL_SKIP: no shell coming (<= max) -> straight to capture.
      if kill_swerve_skip(goal, state, world, info, now, "engage") then return end
      if BRAIN_DEBUG_MODE and BRAIN_LOG_SWERVE then
        print2(string.format(
          "SWERVE_ENTER t=%d site=engage tid=%s goal=(%d,%d) pill_nil=%s hp=%s own=%s in_tank=%s " ..
          "fired=%d in_flight=%d start_hp=%s kill_attempt=%s",
          now, tostring(goal.target_id), pmx, pmy,
          tostring(pill == nil),
          tostring(pill and pill.health), tostring(pill and pill.owner),
          tostring(pill and pill.in_tank),
          bullets_fired, on_target_in_flight,
          tostring(goal._charge_start_hp), tostring(goal._kill_attempt)))
      end
      enter_swerve(goal, world, state, info, pmx, pmy, "kill")
      goal._swerve_pill_dead = (pill_hp <= 0)
      print(string.format(TAG .. " ATTACK: immediate swerve (fired=%d in_flight=%d hp=%d kill_attempt=%s start_hp=%s)",
            bullets_fired, on_target_in_flight, pill_hp,
            tostring(goal._kill_attempt), tostring(goal._charge_start_hp)))
    else
      -- Count cumulative hits taken during this engage
      goal._engage_hits = (goal._engage_hits or 0) + hits_taken

      -- Swerve early: after taking ATTACK_CURVE_AFTER_HITS hits, dodge
      -- This triggers while crosshairs are still on pill — preemptive evasion.
      -- Skip when the ONE-TIME soak decision (committed at charge) says soak AND
      -- the pill is at its last HP: buck in to finish instead of peeling off.
      local _soak_ok = commit_soak_finish(goal, state, info)
      local _tank_finish = _soak_ok and pill and (pill.health or 0) > 0
                           and (pill.health or 0) <= (C.TANK_FINISH_MAX_HP or 3)
                           and (pill.anger or 0) <= (C.TANK_FINISH_MAX_ANGER or 0.25)
                           and not (goal._pt2 and goal._pt2.finish)  -- v2 finish: swerve stays on
      -- "Blitz only when hit": an UNDAMAGED committed blitzer in a 3+ party holds
      -- its proactive swerves. Folded into _kill_locked (kills that disjunct in
      -- BOTH should_swerve and the crosshairs_off branch) and added to the
      -- crosshairs_off condition below so the ANGER disjunct routes to post_engage
      -- (same as a suicider) rather than dodging. Hits-taken and pill-dead are not
      -- gated; while _commit_hold holds we are undamaged, so _engage_hits is 0.
      local _commit_hold = blitz_commit_hold(goal, state, info, now)
      -- Last sure shot fired (in-flight on-target shells already cover the pill's
      -- remaining HP) → kill is locked, dodge now. Only on a kill attempt, and
      -- not while soaking the last HP of a calm pill.
      local _kill_locked = goal._kill_attempt
                           and (goal._on_target_in_flight or 0) >= pill_hp
                           and pill_hp > 0 and not _tank_finish
      -- "Blitz only when hit": an undamaged committed blitzer in a 3+ party holds
      -- its PROACTIVE (crosshairs-ON) dodge -- keep firing instead of peeling off.
      -- The crosshairs-OFF threat case below RE-AIMS rather than retreating; the
      -- dodge resumes once hit (_commit_hold releases on the armour drop). NOTE
      -- _kill_locked stays ungated so the crosshairs-off branch can still see the
      -- threat and re-aim on it.
      local should_swerve = (goal._engage_hits >= C.ATTACK_CURVE_AFTER_HITS or _kill_locked)
                            and not _tank_finish and not _commit_hold
      -- Pill-suicider: hits taken and a locked kill are NOT reasons to peel off
      -- — it stands in the fire and keeps shooting until the pill dies (the
      -- pill_hp<=0 branch above then hands straight to capture_pill with no
      -- swerve at all). The crosshairs_off exit below is left alone: that one
      -- isn't a dodge, it means we can no longer hit anything from here, and a
      -- suicider with no shot has nothing to be brave about — but it routes to
      -- post_engage, never to a swerve.
      if should_swerve and state.is_pill_suicider then
        should_swerve = false
        if BRAIN_DEBUG_MODE then print2(string.format("SWERVE_SKIP t=%d site=engage_dodge reason=pill_suicider hits=%s kill_locked=%s", now, tostring(goal._engage_hits), tostring(_kill_locked))) end
      end

      -- Also check if crosshairs off pill (knocked out of range)
      -- Float angle so the displayed crosshair matches the engine's
      -- actual firing direction; info.direction is a floor and would
      -- show the crosshair offset from the true shell path.
      -- C.SHELL_MODEL_RULES_ALL: the burst of the longest sight from the
      -- rules (off: 7.0 tiles, 128 * 14 wu).
      local _ON = KL.all_on()
      local cx, cy = U.crosshair_at(info.tankx, info.tanky,
                                    info.tank_angle or info.direction,
                                    KL.max_travel(_ON) / 256.0)
      local cdx, cdy = cx - (pmx + 0.5), cy - (pmy + 0.5)
      local crosshairs_off = math.sqrt(cdx * cdx + cdy * cdy) > 0.7

      if should_swerve or crosshairs_off then
        local pill_anger = pill and pill.anger or 0
        -- (suicider: should_swerve is already false above, so we only get here
        -- on crosshairs_off — route that to post_engage, never to a swerve.)
        if (pill_anger > C.ANGER_ATTACK_THRESHOLD or _kill_locked)
           and not state.is_pill_suicider then
          if _commit_hold then
            -- Held blitzer keeps its sight on the pill; the dodge resumes once hit (_commit_hold false).
            goal.substate = "aim"
            goal.aim_tick = now
            if BRAIN_DEBUG_MODE then print2(string.format("SWERVE_SKIP t=%d site=engage_dodge reason=blitz_commit_hold party=%s -> re-aim anger=%.2f kill_locked=%s", now, tostring(goal._blitz_party), pill_anger, tostring(_kill_locked))) end
          else
          -- Pill angry, OR the kill is already locked (last sure shot fired) —
          -- swerve to dodge (defensive, so a diverging shell re-engages). The
          -- kill-locked case dodges regardless of anger instead of falling to
          -- post_engage, so we never abandon the take with the pill still alive.
          if BRAIN_DEBUG_MODE and BRAIN_LOG_SWERVE then
            print2(string.format(
              "SWERVE_ENTER t=%d site=engage_dodge tid=%s goal=(%d,%d) pill_nil=%s hp=%s own=%s in_tank=%s " ..
              "hits=%s anger=%.2f xhair_off=%s",
              now, tostring(goal.target_id), pmx, pmy,
              tostring(pill == nil),
              tostring(pill and pill.health), tostring(pill and pill.owner),
              tostring(pill and pill.in_tank),
              tostring(goal._engage_hits), pill_anger, tostring(crosshairs_off)))
          end
          enter_swerve(goal, world, state, info, pmx, pmy, "defensive")
          print(string.format(TAG .. " ATTACK: swerving (hits=%d anger=%.2f xhair_off=%s)",
                goal._engage_hits or 0, pill_anger, tostring(crosshairs_off)))
          end
        else
          if BRAIN_DEBUG_MODE and state.is_pill_suicider and (pill_anger > C.ANGER_ATTACK_THRESHOLD or _kill_locked) then
            print2(string.format(
              "SWERVE_SKIP t=%d site=engage_dodge_anger reason=pill_suicider anger=%.2f kill_locked=%s xhair_off=%s",
              now, pill_anger, tostring(_kill_locked), tostring(crosshairs_off)))
          end
          -- Pill is calm (or we're a suicider, which never dodges) — go
          -- straight to loiter/refuel decision
          goal.substate = "post_engage"
          goal._post_engage_tick = now
        end
      -- Abort if can't aim within 3 seconds (~150 ticks)
      elseif goal.engage_tick and not goal._engage_aimed
             and (now - goal.engage_tick) > 150 then
        print(TAG .. " ATTACK: engage timeout — can't aim, aborting")
        clear_attack_goal(state, "engage aim timeout (>150t)")
      end
    end
    -- Fall through to draw
  end

  -- ══════════════════════════════════════════════════════════════════
  -- loiter: wait outside pill range for anger to decay, then re-engage
  -- ══════════════════════════════════════════════════════════════════
  if goal.substate == "loiter" then
    if not pill or pill.health <= 0 then
      -- Pill killed (by us-via-leftover-shells or by an ally) while
      -- we waited. Release to capture_pill via the normal selector
      -- instead of locking into rush — see swerve completion above.
      mark_kill_pickup(state, goal.target_id, goal.mx, goal.my, now)
      clear_attack_goal(state, "pill died during loiter")
      print(TAG .. " ATTACK: pill died during loiter — releasing to capture_pill")
    elseif pill.anger and pill.anger < C.ANGER_ATTACK_THRESHOLD then
      -- Pill calmed down — re-engage with a FULL fresh plan. We have
      -- to wipe everything plan_position will re-derive (scan grid,
      -- PPT decision, shield-scan, chosen aim, ranged-armour
      -- counters) so a take that was PPT against a tough pill
      -- doesn't re-enter PPT machinery against the same pill now at
      -- 1-2 HP — the right move on a weakened pill is the cheap
      -- engage path, but only plan_position knows that.
      goal.substate              = "plan_position"
      goal.scan_spots            = nil
      goal._plan_show_tick       = nil
      goal._plan_logged          = nil
      goal._is_ppt               = nil
      goal._shield_scan          = nil
      goal._aim_locked           = nil
      goal._pre_aim_locked       = nil
      goal._finetune_taps        = nil
      goal._finetune_start       = nil
      goal._finetune_path        = nil
      goal._finetune_on_pill     = nil
      goal.aim_mx                = nil
      goal.aim_my                = nil
      goal.aim_wx                = nil
      goal.aim_wy                = nil
      goal.aim_idx               = nil
      goal.through_walls         = nil
      goal._shoot_armour         = nil
      goal._shoot_shells         = nil
      goal._shoot_hits_total     = nil
      goal._shoot_progress_hp    = nil
      goal._shoot_progress_tick  = nil
      goal._engage_armour        = nil
      goal._engage_hits          = nil
      goal._charge_braking       = nil
      goal._charge_shells        = nil
      goal._charge_start_hp      = nil
      goal._kill_attempt         = nil
      goal._bullets_needed       = nil
      goal._on_target_in_flight  = nil
      goal._swerve_extends       = nil
      print(string.format(TAG ..
        " ATTACK: pill cooled (anger=%.2f, hp=%d), re-planning from scratch",
        pill.anger, pill.health or 0))
    elseif goal._loiter_start and (now - goal._loiter_start) > effective_anger_wait_max(pill, info) then
      -- Loitered too long. Same fix as post_engage refuel branch
      -- below: don't clear_attack_goal (causes capture_base to steal
      -- via cur_group=none penalty stack). Instead request urgent
      -- replan while keeping goal.kind=attack_pill so the wounded
      -- pill stays competitive as the incumbent.
      state.wounded_pill = { id = goal.target_id, mx = pmx, my = pmy, hp = pill.health, tick = now, owner = pill.owner }
      state._force_replan_reason = "loiter_timeout"
      goal.substate    = "plan_position"
      goal.scan_spots  = nil
      if BRAIN_DEBUG_MODE then
        print(TAG .. " ATTACK: loiter timeout — requesting replan")
      end
    end
    -- Fall through to draw
  end

  -- ══════════════════════════════════════════════════════════════════
  -- swerve: hard turn to dodge pill's predictive aim after engage
  -- ══════════════════════════════════════════════════════════════════
  if goal.substate == "swerve" then
    -- Per-tick swerve trace: capture pill state every tick we're in
    -- swerve so we can pinpoint the exact tick a pill flipped to
    -- dead/friendly/nil. BRAIN_LOG_SWERVE-gated so it's opt-in even
    -- with debug on (chatty — fires every swerve tick).
    if BRAIN_DEBUG_MODE and BRAIN_LOG_SWERVE then
      local pat_key = pmy * 256 + pmx
      local entries = world.pill_at and world.pill_at[pat_key] or nil
      local n_entries = entries and #entries or 0
      local target_id = goal.target_id
      local pby_id = target_id and world.pills and world.pills[target_id] or nil
      print2(string.format(
        "SWERVE_TICK t=%d goal=(%d,%d) tid=%s pill_nil=%s hp=%s own=%s in_tank=%s " ..
        "pmx=%s pmy=%s last_seen=%s pat_n=%d " ..
        "byid_hp=%s byid_own=%s byid_in_tank=%s byid_tile=(%s,%s) " ..
        "left=%s turn_left=%s sw_dead=%s on_target=%s extends=%s carried=%s",
        now, pmx, pmy, tostring(target_id),
        tostring(pill == nil),
        tostring(pill and pill.health), tostring(pill and pill.owner),
        tostring(pill and pill.in_tank),
        tostring(pill and pill.mx), tostring(pill and pill.my),
        tostring(pill and pill.last_seen),
        n_entries,
        tostring(pby_id and pby_id.health),
        tostring(pby_id and pby_id.owner),
        tostring(pby_id and pby_id.in_tank),
        tostring(pby_id and pby_id.mx),
        tostring(pby_id and pby_id.my),
        tostring(goal._swerve_ticks_left),
        tostring(goal._swerve_turn_ticks_left),
        tostring(goal._swerve_pill_dead),
        tostring(goal._on_target_in_flight),
        tostring(goal._swerve_extends),
        tostring(info.carried_pills)))
    end

    -- If pill dies mid-swerve, shorten the turn portion to 25 ticks remaining
    if not goal._swerve_pill_dead then
      local pill_now_dead = (not pill or pill.health <= 0)
      if pill_now_dead then
        goal._swerve_pill_dead = true
        if BRAIN_DEBUG_MODE then
          print2(string.format(
            "SWERVE_PILL_DEAD_LATCH t=%d goal=(%d,%d) tid=%s reason=%s hp=%s own=%s in_tank=%s",
            now, pmx, pmy, tostring(goal.target_id),
            (pill == nil) and "pill_nil" or "health<=0",
            tostring(pill and pill.health),
            tostring(pill and pill.owner),
            tostring(pill and pill.in_tank)))
        end
        if (goal._swerve_turn_ticks_left or 0) > C.SWERVE_TURN_TICKS then
          goal._swerve_turn_ticks_left = C.SWERVE_TURN_TICKS
          if (goal._swerve_ticks_left or 0) > C.SWERVE_TOTAL_TICKS then
            goal._swerve_ticks_left = C.SWERVE_TOTAL_TICKS
          end
          print(TAG .. " ATTACK: swerve shortened — pill confirmed dead")
        end
      end
    end
    -- Threat-driven swerve lifecycle (armed / unloaded). `active` = at least one
    -- hostile/neutral shell WILL HIT us — its closest approach computed in our
    -- MOVING frame (relative velocity) lands within SWERVE_HIT_RADIUS_WU, i.e. a
    -- red marker sits ON the tank. So `active` already accounts for our dodge:
    -- once we maneuver out of every shell's path, nothing hits and active drops.
    --   * UNLOADED at start. If nothing is going to hit us within SWERVE_ARM_TIMEOUT
    --     (~1s), no fire is connecting -> finish (peel off, nothing to dodge).
    --   * ARMS the first tick `active` is true (a shot will hit on our current line).
    --   * Once ARMED: keep swerving while `active`; finish the instant it isn't —
    --     no red marker on the tank means we've dodged them all.
    local active, shell_detail = danger.shells_incoming_near(info, info.tankx, info.tanky)
    goal._swerve_shell_detail = shell_detail  -- stashed for the viz draw below
    local elapsed = now - (goal._swerve_start or now)
    local finish = false
    if not goal._swerve_armed then
      if active then
        goal._swerve_armed = true
        if BRAIN_DEBUG_MODE then print2(string.format("SWERVE_ARMED t=%d after %dt", now, elapsed)) end
      elseif elapsed >= (C.SWERVE_ARM_TIMEOUT_TICKS or 50) then
        finish = true
        if BRAIN_DEBUG_MODE then print2(string.format("SWERVE_TIMEOUT t=%d — never armed in %dt", now, elapsed)) end
      end
    elseif not active then
      finish = true
      if BRAIN_DEBUG_MODE then print2(string.format("SWERVE_DISARM t=%d — threat cleared", now)) end
    end
    -- The evasive TURN portion still counts down (it steers the dodge) but no
    -- longer gates completion — threat presence does.
    if (goal._swerve_turn_ticks_left or 0) > 0 then
      goal._swerve_turn_ticks_left = goal._swerve_turn_ticks_left - 1
    end
    -- PT2_FINISH_SWERVE_TURN_TICKS (Andrew, Nov 17): on pill take v2's
    -- finish path the swerve ends when its turn ticks run out, not when the
    -- shells stop. A dead pill goes to capture_pill; a live one with our
    -- shells still on the way waits for them (the extend branch below);
    -- else post_engage picks the next move.
    if not finish and (C.PT2_FINISH_SWERVE_TURN_TICKS or 0) > 0
       and goal._pt2 and goal._pt2.finish
       and (goal._swerve_turn_ticks_left or 0) <= 0 then
      finish = true
      if BRAIN_DEBUG_MODE and not goal._pt2_fin_swerve_done then
        goal._pt2_fin_swerve_done = true
        print2(string.format("PT2_FINISH_SWERVE_DONE t=%d after %dt active=%s",
          now, elapsed, tostring(active)))
      end
    end
    goal._swerve_ticks_left = finish and 0 or 1
    if goal._swerve_ticks_left <= 0 then
      -- Swerve done — check if pill died.
      -- Detailed diagnostic logged BEFORE the dead-check so we can see
      -- exactly which state drove the decision. BRAIN_LOG_SWERVE gate.
      if BRAIN_DEBUG_MODE and BRAIN_LOG_SWERVE then
      local pat_key = pmy * 256 + pmx
      local entries = world.pill_at and world.pill_at[pat_key] or nil
      local n_entries = entries and #entries or 0
      local entry_dump = ""
      if entries then
        for ei, e in ipairs(entries) do
          local ep = e.pill
          entry_dump = entry_dump .. string.format(
            " [e%d id=%s hp=%s own=%s in_tank=%s mx=%s my=%s last_seen=%s]",
            ei, tostring(e.idnum or e.id),
            tostring(ep and ep.health), tostring(ep and ep.owner),
            tostring(ep and ep.in_tank),
            tostring(ep and ep.mx), tostring(ep and ep.my),
            tostring(ep and ep.last_seen))
        end
      end
      local target_id = goal.target_id
      local pby_id = target_id and world.pills and world.pills[target_id] or nil
      print2(string.format(
        "SWERVE_END t=%d goal=(%d,%d) target_id=%s pill_nil=%s " ..
        "pill.health=%s pill.owner=%s pill.in_tank=%s pill.mx=%s pill.my=%s pill.last_seen=%s " ..
        "swerve_pill_dead=%s on_target_in_flight=%s swerve_extends=%s " ..
        "carried_pills=%s pat_n=%d pat=%s " ..
        "byid_hp=%s byid_own=%s byid_in_tank=%s byid_tile=(%s,%s)",
        now, pmx, pmy, tostring(target_id),
        tostring(pill == nil),
        tostring(pill and pill.health), tostring(pill and pill.owner),
        tostring(pill and pill.in_tank),
        tostring(pill and pill.mx), tostring(pill and pill.my),
        tostring(pill and pill.last_seen),
        tostring(goal._swerve_pill_dead),
        tostring(goal._on_target_in_flight),
        tostring(goal._swerve_extends),
        tostring(info.carried_pills),
        n_entries, entry_dump,
        tostring(pby_id and pby_id.health),
        tostring(pby_id and pby_id.owner),
        tostring(pby_id and pby_id.in_tank),
        tostring(pby_id and pby_id.mx),
        tostring(pby_id and pby_id.my)))
      end -- BRAIN_DEBUG_MODE (SWERVE_END diag)
      -- C.PT2_FINISH_CAPTURE_LOCK (Andrew, Nov 17): on the finish path, when
      -- the turn ticks are out, the pill lives and our kill shell is in the
      -- air, drive to a dead pill for as long as the shell flies, if the
      -- armour check passes (pt2_kill_lock.lua). Tried once per swerve; a
      -- skip keeps the old wait (the extend branch below).
      local _klock = nil
      if C.PT2_FINISH_CAPTURE_LOCK and pill and pill.health > 0
         and goal._pt2 and goal._pt2.finish and not goal._pt2_lock_tried
         and (goal._swerve_turn_ticks_left or 0) <= 0
         and (goal._on_target_in_flight or 0) >= pill.health then
        _klock = require("pt2_kill_lock").try_start(state, world, info, goal, pill, now)
      end
      if not pill or pill.health <= 0 then
        -- Drop the attack_pill goal, then hand it straight to capture_pill on
        -- the pill we just killed. The old behaviour left goal=none and waited
        -- for the next replan to pick the body out of the pool — a gap refuel
        -- or flee could win. handoff_to_capture_pill installs the goal now AND
        -- raises _force_replan_reason, so the selector (Override 3b, with its
        -- ally handoff and reachability way-out) still gets its say next tick;
        -- it just never sees a tick where we have no goal at all. If the
        -- handoff refuses (ally already capturing, pill carried/gone), we fall
        -- back to the old release-to-the-selector behaviour.
        local _pid = goal.target_id
        mark_kill_pickup(state, _pid, goal.mx, goal.my, now)
        clear_attack_goal(state, "swerve done, pill dead")
        if handoff_to_capture_pill(state, world, info, _pid, now) then
          print(TAG .. " ATTACK: swerve done, pill dead — taking capture_pill on it")
        else
          print(TAG .. " ATTACK: swerve done, pill dead — releasing to capture_pill")
        end
      elseif _klock then
        clear_attack_goal(state, "pt2 finish: capture lock while our kill shell flies")
        require("pt2_kill_lock").install(state, world, info, _klock, now)
        return
      elseif (goal._on_target_in_flight or 0) >= pill.health then
        -- Pill still alive but enough on-target shells are in flight
        -- to expect a kill. Don't drop into post_engage yet (it'd
        -- pick loiter/refuel based on the pill being "alive" before
        -- our inbound shells finish the job). Extend the swerve a
        -- bit and recheck — usually the in-flight shots resolve
        -- within a tick or two. Cap the extensions so a stuck
        -- in-flight count can't loop forever.
        goal._swerve_extends = (goal._swerve_extends or 0) + 1
        if goal._swerve_extends <= 30 then
          goal._swerve_ticks_left = 1
          if goal._swerve_extends == 1 then
            print(string.format(TAG ..
              " ATTACK: swerve extending — %d on-target in flight vs hp=%d",
              goal._on_target_in_flight or 0, pill.health))
          end
        else
          -- Give up extending; treat as a real swerve completion.
          if state.command_goal then
            print(TAG .. " ATTACK: command pill take done — releasing command, replanning")
            state.command_goal = nil
            clear_attack_goal(state, "command take done (swerve extends exhausted)")
          else
            goal.substate = "post_engage"
            goal._post_engage_tick = now
            print(TAG .. " ATTACK: swerve done (extends exhausted), evaluating next move")
          end
        end
      else
        -- If this was a manual command (ctrl-click), clear it so normal
        -- goal selection takes over instead of loitering/refueling.
        if state.command_goal then
          print(TAG .. " ATTACK: command pill take done — releasing command, replanning")
          state.command_goal = nil
          clear_attack_goal(state, "command take done (swerve complete)")
        else
          goal.substate = "post_engage"
          goal._post_engage_tick = now
          print(TAG .. " ATTACK: swerve done, evaluating next move")
        end
      end
    end
    -- HUD overlay: show raw swerve goal._* values (screen-relative)
    if BRAIN_DEBUG_MODE and viz.is_on("hud_swerve_debug") then
      viz.hud_text("hud_swerve_debug", 10, 80,  "SWERVE", "topleft", 255, 255, 100, 255)
      viz.hud_text("hud_swerve_debug", 10, 100, "_swerve_ticks_left=" .. tostring(goal._swerve_ticks_left), "topleft", 255, 255, 100, 255)
      viz.hud_text("hud_swerve_debug", 10, 120, "_swerve_turn_ticks_left=" .. tostring(goal._swerve_turn_ticks_left), "topleft", 255, 255, 100, 255)
      viz.hud_text("hud_swerve_debug", 10, 140, "_swerve_pill_dead=" .. tostring(goal._swerve_pill_dead), "topleft", 255, 255, 100, 255)
    end
    -- Incoming-shell scan (relative frame): for each hostile/neutral shell, a line
    -- to its closest-approach point computed against our MOVING tank. RED = it'll
    -- HIT (relative CPA within SWERVE_HIT_RADIUS_WU → marker sits on the tank),
    -- GREEN = it misses. Yellow ring = scan radius; orange ring = the hit zone.
    -- The cyan ghost is where we PREDICT the tank to be (our velocity projected
    -- forward) — the path the dodge math projects against.
    if BRAIN_DEBUG_MODE and viz.is_on("swerve_shell_scan") then
      local tcx = info.tankx / 256.0
      local tcy = info.tanky / 256.0
      viz.circle("swerve_shell_scan", tcx, tcy, (C.SWERVE_SHELL_NEAR_WU or 400) / 256.0, 255, 255, 0, 90)
      viz.circle("swerve_shell_scan", tcx, tcy, (C.SWERVE_HIT_RADIUS_WU or 160) / 256.0, 255, 140, 0, 150)
      -- Predicted tank position: project our CURRENT velocity over the CPA horizon
      -- (tank advances info.speed/8 WU per sim step — the SAME term the relative
      -- CPA subtracts). If this ghost's heading/length looks wrong, the tank
      -- velocity feeding the dodge is wrong.
      local _tstep = (info.speed or 0) / 8
      local _hz    = C.SHELL_MAX_STEPS or 64
      local _ptx = (info.tankx + U.bsin_f(info.direction or 0) * _tstep * _hz) / 256.0
      local _pty = (info.tanky - U.bcos_f(info.direction or 0) * _tstep * _hz) / 256.0
      viz.line("swerve_shell_scan", tcx, tcy, _ptx, _pty, 120, 200, 255, 160)
      viz.circle("swerve_shell_scan", _ptx, _pty, 0.5, 120, 200, 255, 200)
      viz.text("swerve_shell_scan", _ptx, _pty - 0.7, "predicted tank", "center", 120, 200, 255, 220, 0.35)
      local detail = goal._swerve_shell_detail
      if detail then
        for _, s in ipairs(detail) do
          local r, g, b = 80, 255, 80
          if s.threat then r, g, b = 255, 60, 60 end
          viz.line("swerve_shell_scan", s.sx / 256.0, s.sy / 256.0, s.cx / 256.0, s.cy / 256.0, r, g, b, 220)
          viz.circle("swerve_shell_scan", s.cx / 256.0, s.cy / 256.0, 0.12, r, g, b, 220)
        end
      end
      viz.hud_text("swerve_shell_scan", 10, 160,
        string.format("swerve %s  active=%s%s",
          goal._swerve_armed and "ARMED" or "unloaded", tostring(active),
          (not goal._swerve_armed) and string.format("  (arm-timeout %d/%d)", now - (goal._swerve_start or now), C.SWERVE_ARM_TIMEOUT_TICKS or 50) or ""),
        "topleft", 255, 200, 100, 255)
    end
    -- During swerve: do NOT check pill health or allow any interrupts.
    -- Swerve MUST complete to minimize damage taken.
    -- Fall through to draw
  end

  -- ══════════════════════════════════════════════════════════════════
  -- post_engage: decide loiter vs refuel after engage/swerve
  -- ══════════════════════════════════════════════════════════════════
  if goal.substate == "post_engage" then
    local pill_anger = pill and pill.anger or 1.0
    local ticks_to_calm = math.max(0, (pill_anger - C.ANGER_ATTACK_THRESHOLD) * C.PILL_ANGER_DECAY)

    local refuel_cost = math.huge
    for _, b in pairs(world.bases) do
      if b.owner == "friendly" then
        local there = cpf.estimate_cost(tmx, tmy, b.mx, b.my, info.inboat and 1 or 0)
        local back  = cpf.estimate_cost(b.mx, b.my, pmx, pmy, 0)
        local trip = there + back + 100
        if trip < refuel_cost then refuel_cost = trip end
      end
    end

    local _anger_wait_max = effective_anger_wait_max(pill, info)
    if ticks_to_calm < refuel_cost and ticks_to_calm < _anger_wait_max then
      goal.substate = "loiter"
      goal._loiter_start = now
      print(string.format(TAG .. " ATTACK: loitering (wait=%d vs refuel=%d, cap=%d hp=%d arm=%d)",
            math.floor(ticks_to_calm), refuel_cost < math.huge and math.floor(refuel_cost) or 99999, math.floor(_anger_wait_max), pill and pill.health or -1, info.armour or -1))
    else
      -- Refuel beats loiter for this take. Don't clear_attack_goal here
      -- — that drops state.goal to none, and on the next replan EVERY
      -- candidate (including the wounded pill we want to come back to)
      -- pays the +sw+commit hysteresis penalty because cur_group=none.
      -- That penalty stack lets capture_base steal the goal even when
      -- the wounded pill is 1 HP. Instead: keep goal.kind=attack_pill
      -- so cur_group stays "attack", flag the brain to replan urgently,
      -- and reset substate to plan_position so if pick_goal keeps us
      -- on this pill the take continues from a fresh scan. If refuel
      -- really is cheaper (low armour → low pool-1 urgency score), it
      -- wins the competition and we bail normally.
      state.wounded_pill = { id = goal.target_id, mx = pmx, my = pmy, hp = pill and pill.health or 0, tick = now, owner = pill and pill.owner or nil }
      state._force_replan_reason = "post_engage_refuel"
      goal.substate    = "plan_position"
      goal.scan_spots  = nil  -- force fresh plan_position scan if we stay
      if BRAIN_DEBUG_MODE then
        print(string.format(TAG .. " ATTACK: refuel may beat loiter (wait=%d vs refuel=%d) — requesting replan",
              math.floor(ticks_to_calm), refuel_cost < math.huge and math.floor(refuel_cost) or 99999))
      end
    end
    -- Fall through to draw
  end

  -- ══════════════════════════════════════════════════════════════════
  -- rush: pill dead, drive to pill tile to capture
  -- ══════════════════════════════════════════════════════════════════
  if goal.substate == "rush" then
    if pill and pill.health > 0 then
      -- Pill came back (repaired?), re-engage
      goal.substate = "engage"
    end
    -- Fall through to draw
  end

  -- ══════════════════════════════════════════════════════════════════
  -- DRAW swerve direction choice (left/right cover sample lines)
  -- ══════════════════════════════════════════════════════════════════
  if BRAIN_DEBUG_MODE and goal._swerve_viz and viz.is_on("swerve_dir_choice") then
    local sv = goal._swerve_viz
    -- Color: chosen side bright green, unchosen dim red
    local lr, lg, lb = (sv.chosen == 1) and 50  or 200,
                       (sv.chosen == 1) and 255 or 50,
                       50
    local rr, rg, rb = (sv.chosen == -1) and 50  or 200,
                       (sv.chosen == -1) and 255 or 50,
                       50
    -- Mark the sample point with a small dot circle
    viz.circle("swerve_dir_choice", sv.lfx, sv.lfy, 0.25, lr, lg, lb, 220)
    viz.circle("swerve_dir_choice", sv.rfx, sv.rfy, 0.25, rr, rg, rb, 220)
    -- Blue outlines around each tile considered for cover (re-walk for viz)
    local function noop() end
    U.line_walk(sv.lfx, sv.lfy, sv.pcx, sv.pcy, noop, {50, 100, 255, 200}, "bpc_cover_samples")
    U.line_walk(sv.rfx, sv.rfy, sv.pcx, sv.pcy, noop, {50, 100, 255, 200}, "bpc_cover_samples")
    -- Draw the LOS line from each sample to the pill
    viz.line("swerve_dir_choice", sv.lfx, sv.lfy, sv.pcx, sv.pcy, lr, lg, lb, 200)
    viz.line("swerve_dir_choice", sv.rfx, sv.rfy, sv.pcx, sv.pcy, rr, rg, rb, 200)
    -- Cover scores at each sample
    viz.text("swerve_dir_choice", sv.lfx, sv.lfy - 0.3, "L=" .. sv.left_cover,  "center", lr, lg, lb, 255)
    viz.text("swerve_dir_choice", sv.rfx, sv.rfy - 0.3, "R=" .. sv.right_cover, "center", rr, rg, rb, 255)
  end

  -- Shield-scan overlay: 8 candidate spots + winner blocker tiles.
  -- Drawn while planning so a human can see where the alternate
  -- standoffs landed and what's giving cover. Draws every tick the
  -- goal still owns _shield_scan — but ONLY when that scan is for the
  -- pill this goal is currently taking. A _shield_scan can leak across a
  -- re-target (goal object reused for a new pill before the scan is
  -- recomputed/cleared); without this guard the followed tank would show
  -- a different pill's candidate cluster — a take it's no longer on.
  -- (Followed-tank filtering is already handled by the host binding
  -- overlay_* only in the followed bot, so this is purely the pill guard.)
  -- Pill take v2 layers (pt2_viz.lua): drawn from v2's kept result.
  if BRAIN_DEBUG_MODE and goal._pt2_viz then require("pt2_viz").draw(goal) end
  local _ssc = goal._shield_scan
  if _ssc and _ssc.pill and _ssc.pill.mx == goal.mx and _ssc.pill.my == goal.my then
    shield.draw_overlay(_ssc, now)

    -- Pronounced TARGET marker on the chosen aim point. Drawn on top
    -- of the per-aim borders so the user can verify the corner the
    -- shield scan actually chose vs which one charge/shoot is using.
    -- Stays visible during all PPT substates (in_range_position /
    -- in_range_aim / shoot_pill) and the legacy aim/charge/engage
    -- substates too.
    if BRAIN_DEBUG_MODE and goal.aim_mx and goal.aim_my and viz.is_on("pill_take_target") then
      local ax, ay = goal.aim_mx, goal.aim_my
      -- Three concentric magenta circles + crosshair lines. Sized so the
      -- visible mass fits inside a single pillbox tile — at the previous
      -- 0.45-tile radius, ~85% of the rings extended outside the tile
      -- when the aim was a corner (pmx+0.06, pmy+0.06), making the
      -- marker look like it was sitting OUTSIDE the pill.
      viz.circle("pill_take_target", ax, ay, 0.10, 255, 0, 255, 230)
      viz.circle("pill_take_target", ax, ay, 0.06, 255, 0, 255, 240)
      viz.circle("pill_take_target", ax, ay, 0.03, 255, 0, 255, 255)
      viz.line("pill_take_target", ax - 0.18, ay,        ax + 0.18, ay,        255, 0, 255, 255)
      viz.line("pill_take_target", ax,         ay - 0.18, ax,         ay + 0.18, 255, 0, 255, 255)
      viz.text("pill_take_target", ax + 0.12, ay - 0.18, "TARGET",
                   "topleft", 255, 100, 255, 255, 0.35)
      -- Pre-aim point (in_range_aim_pre only): what steering actually aims
      -- at during that substate — 3 game-px OUTSIDE the tile edge on the
      -- chosen-corner side (center aims: the center, no marker offset).
      -- Without this, the magenta crosshair (the FINAL corner, deliberately
      -- INSIDE the tile) makes pre-aim look like it never leaves the pill.
      if goal.substate == "in_range_aim_pre" and goal.aim_pre_mx and goal.aim_pre_my then
        local px, py = goal.aim_pre_mx, goal.aim_pre_my
        viz.circle("pill_take_target", px, py, 0.10, 255, 160, 40, 230)
        viz.line("pill_take_target", px - 0.14, py, px + 0.14, py, 255, 160, 40, 255)
        viz.line("pill_take_target", px, py - 0.14, px, py + 0.14, 255, 160, 40, 255)
        viz.text("pill_take_target", px + 0.10, py + 0.08, "PRE",
                     "topleft", 255, 180, 60, 255, 0.35)
      end
      -- Live aim accuracy: how many bradians the tank's current
      -- direction is off from a perfect aim at (ax, ay), and the
      -- finetune verdict (does cpf.simulate_shot say the trajectory
      -- crosses the pill tile?). 1 brad = engine quantum, so values
      -- below 1 are unactable but useful as ground truth.
      local aim_dir = U.aim_at_f(info.tankx / 256.0, info.tanky / 256.0,
                                 ax, ay)
      local corr    = U.adiff(U.gun_angle(info), aim_dir)
      local on_pill = goal._finetune_on_pill
      local on_str
      if on_pill == nil then
        on_str = ""
      elseif on_pill then
        on_str = "  [on pill]"
      else
        on_str = "  [OFF]"
      end
      local cr, cg, cb = 255, 100, 255
      if on_pill then cr, cg, cb = 80, 255, 120 end
      if on_pill == false then cr, cg, cb = 255, 200, 80 end
      viz.text("pill_take_target", ax + 0.12, ay + 0.04,
               string.format("corr=%.2f<=1%s", corr, on_str),
               "topleft", cr, cg, cb, 255, 0.30)

      -- Substate progress indicator. Surfaces:
      --   in_range_aim_pre       → PRE-AIM rotating to the right
      --                            side of the pill (orange while
      --                            still rotating, green once
      --                            _pre_aim_locked); shows the aim
      --                            timeout countdown so the user
      --                            can see how close to abort.
      --   in_range_aim           → AIM rotating to the chosen
      --                            corner. Same color/timeout
      --                            convention as PRE-AIM.
      --   in_range_aim_finetune  → FINETUNE per-tick sim verify;
      --                            green when sim hits, orange
      --                            while tapping, with tap counter.
      --   else                   → blank "(awaiting aim lock)".
      local mode_str
      local mr, mg, mb = 200, 200, 200
      if goal.substate == "in_range_aim_pre" then
        local elapsed   = (goal.aim_tick and (now - goal.aim_tick)) or 0
        local timeout   = 150
        if goal._pre_aim_locked then
          mode_str = string.format("PRE-AIM: locked (%dt → AIM)", elapsed)
          mr, mg, mb = 80, 255, 120
        else
          mode_str = string.format("PRE-AIM: rotating (%dt / %dt timeout)",
                                   elapsed, timeout)
          mr, mg, mb = 255, 200, 80
        end
      elseif goal.substate == "in_range_aim" then
        local elapsed   = (goal.aim_tick and (now - goal.aim_tick)) or 0
        local timeout   = 150
        if goal._aim_locked then
          mode_str = string.format("AIM: locked (%dt → FINETUNE)", elapsed)
          mr, mg, mb = 80, 255, 120
        else
          mode_str = string.format("AIM: rotating to corner (%dt / %dt timeout)",
                                   elapsed, timeout)
          mr, mg, mb = 255, 200, 80
        end
      elseif goal.substate == "in_range_aim_finetune" then
        if on_pill then
          mode_str = string.format("FINETUNE: locked (%d taps)",
                                   goal._finetune_taps or 0)
          mr, mg, mb = 80, 255, 120
        else
          -- burst counter: 0..3 inside the tap branch; reaches 3 right
          -- before the forced idle. "next: idle" when burst == 3,
          -- "next: tap (Nt left)" otherwise. Hold ticks set burst=3 to
          -- force an idle on the hold→tap boundary, so the same label
          -- doubles as the post-hold cool-down indicator.
          local burst = goal._finetune_burst or 0
          local next_str
          if burst >= 3 then
            next_str = "next: idle"
          else
            next_str = string.format("next: tap (%dt to skip)", 3 - burst)
          end
          mode_str = string.format("FINETUNE: tap-to-center (%d taps, %s)",
                                   goal._finetune_taps or 0, next_str)
          mr, mg, mb = 255, 200, 80
        end
      else
        mode_str = "(awaiting aim lock)"
      end
      viz.text("pill_take_target", ax + 0.12, ay + 0.16, mode_str,
               "topleft", mr, mg, mb, 255, 0.28)
    end
  end

  -- Build-walls decision banner: re-emit each tick until expiry so the
  -- text actually persists on screen (overlay commands are cleared per
  -- frame). 100 ticks ~= 2 seconds at the 50 Hz sim rate.
  if goal._build_decision_msg and goal._build_decision_until and
     now < goal._build_decision_until and BRAIN_DEBUG_MODE and viz.is_on("build_decision_banner") then
    local twx = info.tankx / 256.0
    local twy = info.tanky / 256.0
    local r, g, b = 255, 240, 100        -- default yellow
    local scale = 0.5
    if goal._build_decision_is_failure then
      r, g, b = 255, 60, 60               -- red for 0-BUILT failures
      scale = 0.7                          -- bigger so it's unmissable
    end
    viz.text("build_decision_banner", twx, twy - 2.0, goal._build_decision_msg,
                 "center", r, g, b, 255, scale)
  end

  -- Build-walls status / timeout countdown. Drawn at TWO positions so
  -- it's always visible: once next to the standoff (in case the camera
  -- is on the pill), once next to the tank (in case the camera is on
  -- the tank). Shows three states:
  --   - countdown (queue active)
  --   - "build pending" (scan winner exists, queue not yet built)
  --   - nothing if no shield scan at all
  if goal._shield_scan then
    -- Color helper: drains green -> yellow -> red as fraction goes
    -- from 1 (fresh) to 0 (timeout).
    local function color_for(frac)
      if frac > 0.5 then return 100, 230, 100
      elseif frac > 0.2 then return 230, 220, 80
      else return 230, 60, 60 end
    end

    local labels = {}  -- list of {label, r, g, b, viz_id}

    -- Approach timeout while in approach substate.
    if goal.substate == "approach" and goal._approach_last_progress
       and goal._approach_timeout_total then
      local total = goal._approach_timeout_total
      local ticks_left = total - (now - goal._approach_last_progress)
      if ticks_left < 0 then ticks_left = 0 end
      local r, g, b = color_for(ticks_left / total)
      labels[#labels + 1] = {
        string.format("APPROACH t-%d (%.1fs)", ticks_left, ticks_left / 50.0),
        r, g, b, "build_status" }
    end

    -- Build-walls: countdown if active, "pending" hint otherwise.
    if goal._wall_build_list and goal._wall_build_last_progress
       and goal._build_timeout_total then
      local total = goal._build_timeout_total
      local ticks_left = total - (now - goal._wall_build_last_progress)
      if ticks_left < 0 then ticks_left = 0 end
      local r, g, b = color_for(ticks_left / total)
      local idx_now = goal._wall_build_idx or 0
      labels[#labels + 1] = {
        string.format("BUILD t-%d (%.1fs)  q=%d/%d",
                      ticks_left, ticks_left / 50.0, idx_now,
                      #goal._wall_build_list),
        r, g, b, "build_status" }
      -- Per-wall stall timer (WALL_STALL_TICKS=250). Tile-type
      -- change (forest→grass after harvest, grass→half-build after
      -- build start) resets it; only fires when the LGM is genuinely
      -- not progressing on this slot.
      if goal._wall_idx_started then
        local STALL = 250
        local stall_left = STALL - (now - goal._wall_idx_started)
        if stall_left < 0 then stall_left = 0 end
        local sr, sg, sb = color_for(stall_left / STALL)
        local cur_target = goal._wall_build_list[idx_now]
        local tt_str = (goal._wall_idx_prev_tt ~= nil)
          and string.format(" tt=%d", goal._wall_idx_prev_tt) or ""
        labels[#labels + 1] = {
          string.format("WALL t-%d (%.1fs) @(%d,%d)%s",
                        stall_left, stall_left / 50.0,
                        cur_target and cur_target.mx or -1,
                        cur_target and cur_target.my or -1,
                        tt_str),
          sr, sg, sb, "build_status" }
      end
    elseif goal.substate ~= "approach" then
      -- Don't double up with the APPROACH timer — only show the
      -- "BUILD pending" line once approach is finished.
      labels[#labels + 1] = {
        string.format("BUILD pending (sub=%s)", goal.substate or "?"),
        180, 180, 180, "build_status" }
    end

    -- Wall-shield builder skip reason — surfaces silent gate failures
    -- (no trees, angry pill, LGM can't reach, path unsafe) right next
    -- to the build queue so the user sees why a wall isn't going up
    -- instead of staring at an idle tank.
    --
    -- Window is generous (200 ticks ≈ 4 s) so a one-off skip stays
    -- legible long enough to read; once a skip is older than that
    -- it's stale and likely no longer the active blocker.
    if goal.substate == "build_walls" and state._wall_shield_skip
       and (now - state._wall_shield_skip.tick) < 200 then
      local s = state._wall_shield_skip
      local parts = {}
      if not s.has_trees    then parts[#parts + 1] =
        string.format("OUT_OF_TREES(have=%d need=%d)",
                      s.trees_have or 0, s.trees_need or 0) end
      if not s.can_reach    then parts[#parts + 1] = "LGM_NO_REACH" end
      if not s.path_safe    then parts[#parts + 1] = "LGM_PATH_UNSAFE" end
      if s.angry_pill_close then parts[#parts + 1] = "ANGRY_PILL_NEAR" end
      if #parts > 0 then
        local age = now - s.tick
        labels[#labels + 1] = {
          string.format("WALL_SKIP (%dt ago): %s @(%d,%d)%s",
                        age, table.concat(parts, " "),
                        s.wx or 0, s.wy or 0,
                        s.force_mode and "  [force_mode: safety bypassed]" or ""),
          230, 80, 80, "wall_skip_reason" }
      end
    end

    -- LGM status during build_walls: if the LGM isn't on the ground
    -- (in tank / dead / parachuting) it physically cannot go out to
    -- build walls.  Surface that directly rather than letting the
    -- user wonder why nothing's happening.
    if goal.substate == "build_walls" and info.man_status ~= nil then
      local lgm_msg
      if info.man_status == C.LGM_INTANK then
        lgm_msg = "LGM_IN_TANK — needs to be dispatched"
      elseif info.man_status == C.LGM_DEAD then
        lgm_msg = "LGM_DEAD — no walls possible until respawn"
      end
      if lgm_msg then
        labels[#labels + 1] = { lgm_msg, 230, 80, 80, "wall_skip_reason" }
      end
    end

    -- Anchor labels near the TANK (not 4 tiles diagonally away from
    -- the standoff — that put them off-screen at normal zoom and the
    -- user reported never seeing the BUILD countdown). Stack 0.6 tile
    -- per line so multiple labels (BUILD + WALL_SKIP + APPROACH) read
    -- vertically.
    do
      local twx = info.tankx / 256.0
      local twy = info.tanky / 256.0
      for i, lbl in ipairs(labels) do
        viz.text(lbl[5],
                     twx + 1.0,
                     twy + 1.5 + (i - 1) * 0.6,
                     lbl[1], "topleft", lbl[2], lbl[3], lbl[4], 255, 0.5)
      end
    end
  end

  -- ══════════════════════════════════════════════════════════════════
  -- DRAW scan results every tick (persisted in goal.scan_spots)
  -- ══════════════════════════════════════════════════════════════════
  if BRAIN_DEBUG_MODE then
  if goal.scan_spots and viz.is_on("attack_scan_spots") then
    -- To see candidate spots for ALL pills (not just the goal), enable
    -- attack_scan_spots_all_pills — the pool-6 evaluator emits per-pill
    -- overlays on its eval tick.
    -- Staged reveal: ticks since the scan completed control how much
    -- of the candidate set is shown.
    --   age 0 → all spots (full scoring grid)
    --   age 1 → only spots in the winning score bucket
    --   age ≥ 2 → only the chosen winner
    -- Falls back to all-then-winner if no scan tick was stamped.
    local now_tick = state and state.tick or 0
    local age = goal._scan_tick and (now_tick - goal._scan_tick) or math.huge
    local mode
    if age <= 0 then mode = "all"
    elseif age == 1 then mode = "bucket"
    else mode = "winner" end
    -- Goal pill renders bolder than pool-6 candidates (alpha_scale 1.5)
    -- via the shared renderer, so any spot-overlay style change happens
    -- in one place.
    M.draw_pill_eval_spots(goal.scan_spots, pmx, pmy,
                           "attack_scan_spots", mode, goal._chosen_deg, 1.5)
    -- Legend for scoring components (only on the all-spots frame)
    if mode == "all" then
      local lx, ly = pmx + 12, pmy - 6
      viz.text("attack_scan_spots", lx, ly,       "Position Score Legend:", "topleft", 255, 200, 0, 255)
      viz.text("attack_scan_spots", lx, ly + 0.7, "A = avg danger in maneuver area", "topleft", 255, 0, 255, 255)
      viz.text("attack_scan_spots", lx, ly + 1.4, "B = hotspot penalty (any tile >= " .. C.ATTACK_DANGER_HOTSPOT .. ")", "topleft", 255, 0, 255, 255)
      viz.text("attack_scan_spots", lx, ly + 2.1, "D = terrain penalty", "topleft", 255, 0, 255, 255)
      viz.text("attack_scan_spots", lx, ly + 2.8, "E = crossfire 10*(N-1) pills", "topleft", 255, 0, 255, 255)
    end

    -- Draw line from scan-time tank position to chosen standoff
    -- (C scores are relative to this position, not current tank position)
    local stmx = goal._scan_tank_mx or tmx
    local stmy = goal._scan_tank_my or tmy
    if goal.standoff_mx then
      viz.line("attack_scan_spots", stmx + 0.5, stmy + 0.5,
                   goal.standoff_mx + 0.5, goal.standoff_my + 0.5, 0, 255, 100, 200)
    end
    -- Mark scan-time tank position (small white square)
    viz.rect("attack_scan_spots", stmx + 0.2, stmy + 0.2, stmx + 0.8, stmy + 0.8, 255, 255, 255, 150)
    -- Mark chosen standoff spot (green) at precise position
    if goal.standoff_fx then
      viz.circle("attack_scan_spots", goal.standoff_fx, goal.standoff_fy, 0.3, 0, 255, 100, 255)
    elseif goal.standoff_mx then
      viz.circle("attack_scan_spots", goal.standoff_mx + 0.5, goal.standoff_my + 0.5, 0.3, 0, 255, 100, 255)
    end
    -- Mark approach point (purple) at the precise float position.
    -- Falls back to tile center if only the integer fields are present.
    if (goal.approach_fx or goal.approach_mx) then
      local afx = goal.approach_fx or (goal.approach_mx + 0.5)
      local afy = goal.approach_fy or (goal.approach_my + 0.5)
      viz.circle("attack_scan_spots", afx, afy, 0.3, 180, 0, 255, 200)
      -- Line from standoff (or pill) through the approach point so the
      -- geometry is visible end-to-end without any tile-snapping.
      local sfx = goal.standoff_fx or (goal.standoff_mx and (goal.standoff_mx + 0.5)) or (goal.mx + 0.5)
      local sfy = goal.standoff_fy or (goal.standoff_my and (goal.standoff_my + 0.5)) or (goal.my + 0.5)
      viz.line("attack_scan_spots", sfx, sfy, afx, afy, 180, 0, 255, 180)
    end
  end
  end -- BRAIN_DEBUG_MODE

end

-- Persistent chosen-standoff marker: solid beige disc + pill id label.
-- Drawn every tick the attack goal has a standoff, so it stays visible
-- until the standoff is replaced (e.g. shield re-pick) or the goal ends.
-- Disc faked with concentric outline circles since the overlay primitive
-- has no fill mode. Drawn from M.update_attack_substate after the body, not
-- at the body's end: the blitz_wait handler returns early every tick, so a
-- parked blitz soldier / commander showed no marker
-- (20261207_003915_1_shakedown_oil bot1 t=19683).
local function draw_standoff_marker(goal)
  if goal.standoff_fx or goal.standoff_mx then
    local sfx = goal.standoff_fx or (goal.standoff_mx + 0.5)
    local sfy = goal.standoff_fy or (goal.standoff_my + 0.5)
    local R, G, B = 245, 222, 179   -- beige
    for i = 0, 10 do
      viz.circle("attack_chosen_standoff_marker",
                 sfx, sfy, 0.45 - i * 0.04, R, G, B, 230)
    end
    if goal.target_id then
      viz.text("attack_chosen_standoff_marker",
               sfx, sfy, tostring(goal.target_id),
               "center", 0, 0, 0, 255)
    end
  end
end

-- A wall-pass take (goal.through_walls, C.ATTACK_PILL_WALL_FALLBACK) runs with
-- spot_margin's walls_ok on, so every shell-line test it makes (re-aim ladder,
-- blitz margin, spot checks) treats built walls as shells to spend. Off again
-- on the way out; walls_reset at the top of each think covers a budget kill.
-- It also draws the standoff marker (draw_standoff_marker above).
local function walls_off(goal, state, ...)
  SM.walls_ok = false
  if goal and state.goal == goal then draw_standoff_marker(goal) end
  return ...
end

function M.update_attack_substate(goal, state, world, info)
  -- C.PT2_FINISH_CAPTURE_LOCK: end the capture lock the tick it must end.
  if state._pt2_lock then
    require("pt2_kill_lock").update(state, world, info, state.tick or 0)
  end
  SM.walls_ok = (goal and goal.through_walls) and true or false
  return walls_off(goal, state, update_attack_substate_body(goal, state, world, info))
end

function M.walls_reset()
  SM.walls_ok = false
end

-- =========================================================================
-- attack_tank: heat a FRIENDLY pillbox mid-fight (C.ATTACK_TANK_HEAT_PILL)
-- =========================================================================
-- While we are fighting enemy tank E, a friendly pill that sits CLOSER to E
-- than we do is a second gun already in position -- but only if it is angry.
--
-- ENGINE FACTS (all cited, none guessed):
--
--  * A pill's "anger" IS its reload period, the `speed` field.
--    PILLBOX_ATTACK_NORMAL = 100 is calm, PILLBOX_MAX_FIRERATE = 6 is as
--    angry as a pill can get   (src/bolo/internal/pillbox.h:46-48).
--  * Anger is NOT additive.  Every shell that DAMAGES a pill HALVES it:
--        speed /= 2, then clamped up to PILLBOX_MAX_FIRERATE
--    (src/bolo/pillbox.c:504-511, and the identical block at :1393-1398).
--    So the ladder from calm is
--        100 -> 50 -> 25 -> 12 -> 6
--    i.e. exactly HEAT_MAX_HITS (4) hits to max heat.  A 5th
--    hit does nothing to speed: the halving is guarded by `speed > 6`.
--  * OUR OWN shell angers our OWN pill, and costs it 1 armour.  The server
--    branch calls pillsDamagePos(sim, mapX, mapY, TRUE, TRUE, owner) for ANY
--    shell landing on a pill tile with NO ownership test at all
--    (src/bolo/shells.c:658-661; the damage itself at pillbox.c:485-487).
--    That is the whole reason for the HP floor below.
--  * Cool-down: coolDown counts down each tick and, at 0, gives back exactly
--    +1 speed and re-arms PILLBOX_COOLDOWN_TIME = 32 ticks
--    (src/bolo/pillbox.c:347-355).  So 6 -> 100 takes 94 x 32 = 3008 ticks --
--    which is what C.PILL_ANGER_DECAY (3000) models.  Our volley is 4 shots
--    = 3 x TANK_RELOAD_TIME (13) = 39 engine ticks plus flight
--    (src/bolo/internal/tank.h:161), over which the pill claws back at most
--    1-2 speed points; the next hit halves them straight back off, so
--    cool-down DURING the volley never adds a shot to the count.  (Worst
--    case the volley ends on speed 7 instead of 6.)
--
-- WHAT THE BRAIN CAN ACTUALLY SEE: not `speed`.  world.lua:285-291 keeps a
-- PROXY, pill.anger in [0,1], which adds C.PILL_ANGER_BUMP (0.3333) per
-- OBSERVED armour drop and decays linearly over PILL_ANGER_DECAY.  Since one
-- observed armour drop == one halving, the proxy is just a hit counter:
--        hits_landed   = round(anger / PILL_ANGER_BUMP)     [0 .. FULL_HITS]
--        shots_needed  = FULL_HITS - hits_landed            [floored at 0]
-- (The proxy saturates at 3 bumps = 0.9999 while the engine wants 4 hits;
-- counting in HITS rather than trusting the proxy's ceiling is what makes the
-- last shot happen.)
--
-- Progress is measured in HITS THAT LANDED -- the pill's observed armour
-- drop since the volley started -- not in key presses, with a bounded miss
-- allowance (ATTACK_TANK_HEAT_MAX_MISSES) on the shells-fired delta so a
-- volley that keeps missing still terminates.

-- HEAT_MAX_HITS is NOT a tunable. It is the length of the engine's halving
-- ladder, counted off src/bolo/pillbox.c:504-511: from PILLBOX_ATTACK_NORMAL
-- (100) the sequence `speed /= 2` clamped up to PILLBOX_MAX_FIRERATE (6) runs
--     100 -> 50 -> 25 -> 12 -> 6
-- and stops, because the halving is guarded by `speed > 6`. Four hits, and a
-- fifth changes nothing. Turning it into a knob would only ever let a bot ask
-- the engine for a fifth halving that does not exist.
local HEAT_MAX_HITS = 4

-- Hits already landed on a pill, inferred from world.lua's anger proxy.
-- The map is pt2_start.anger_hits (shared with the pill take start check
-- and pt2_kill_lock); C.PT2_START_ANGER_RISE picks the rule there.
local function heat_hits_landed(anger)
  local n = require("pt2_start").anger_hits(anger, C.PILL_ANGER_BUMP or 0.3333)
  if n > HEAT_MAX_HITS then n = HEAT_MAX_HITS end
  return n
end

-- Exported for pt2_kill_lock.lua (the pill reload ladder).
M.heat_hits_landed = heat_hits_landed

-- Shells needed to take a pill at `anger` all the way to PILLBOX_MAX_FIRERATE.
function M.heat_pill_shots_needed(anger)
  local n = HEAT_MAX_HITS - heat_hits_landed(anger)
  if n < 0 then n = 0 end
  return n
end

-- HOW MANY HITS THIS PILL'S HEALTH CAN AFFORD (Andrew, 2026-09-06:
-- "proportionally less shots to heat up depending how hurt the pill is").
-- Every heat shell costs the pill 1 armour (src/bolo/shells.c:658-661 ->
-- pillbox.c:485-487), so a wounded pill buys its rate of fire with armour it
-- may not have. The allowance scales linearly from "full health, all four
-- halvings" down to "at the floor, none at all":
--     allowed = round(HEAT_MAX_HITS x (hp - MIN_HP) / (PILLS_MAX_HEALTH - MIN_HP))
--     hp 15 -> 4    13 -> 3    10 -> 2    7 -> 1    6 -> 0    <=5 -> 0
-- NOTE ON ROUNDING: the spec said "floor", but floor sends hp 7 to 0 while the
-- spec's own worked table says 7 -> 1. Rounding reproduces every value in that
-- table (15/13/10/7/6/5 -> 4/3/2/1/0/0); floor reproduces all but hp 7. The
-- enumerated table is the intent, so this rounds.
-- This REPLACES the old per-shot "hp >= 5" test: the cap is computed ONCE at
-- entry, so a pill at 10 fires exactly 2 (its health falling to 8 mid-volley
-- does not re-cap it to 1), and a pill at 6 now fires none at all rather than
-- one-then-stop.
--
-- TWO MODES, so the proportional rule can be benched against the rule it
-- replaced (C.ATTACK_TANK_HEAT_CAP_MODE):
--   "proportional" (default) -- the linear allowance above.
--   "floor"                  -- no proportional cap at all. The volley runs to
--                               shots_needed; the only limit is that a shot
--                               must not take the pill below MIN_HP, so the
--                               allowance is simply hp - MIN_HP (hp 6 buys 1
--                               shot, hp 5 buys none) and the volley ends
--                               `hp_floor` rather than `hp_cap`.
-- Both are clamped to HEAT_MAX_HITS so `allow{n of N}` always reads "n of the
-- N halvings this pill's health can pay for".
local function heat_allowed_shots(hp)
  local min_hp = C.ATTACK_TANK_HEAT_MIN_HP or 5
  local n
  if C.ATTACK_TANK_HEAT_CAP_MODE == "floor" then
    n = (hp or 0) - min_hp
  else
    local span = (C.PILLS_MAX_HEALTH or 15) - min_hp
    if span <= 0 then return 0 end
    n = math.floor(HEAT_MAX_HITS * ((hp or 0) - min_hp) / span + 0.5)
  end
  if n < 0 then n = 0 elseif n > HEAT_MAX_HITS then n = HEAT_MAX_HITS end
  return n
end

-- Euclidean tile distance between two map tiles (centre to centre).
local function heat_tdist(ax, ay, bx, by)
  local dx, dy = ax - bx, ay - by
  return math.sqrt(dx * dx + dy * dy)
end

-- C.ATTACK_TANK_ALARM_ANY_SHELLS: the id of the friendly pill whose defend
-- alarm enemy tank `tid` causes (state._alarm_enemy, written by the last
-- eval_defend_pill_alarm pass), while we hold at least 1 shell. nil = knob
-- off, no shells, or `tid` causes no alarm. A caller waives only its
-- shell-count checks on a non-nil answer; every other check stays.
function M.alarm_any_shells(state, tid, shells)
  if not C.ATTACK_TANK_ALARM_ANY_SHELLS or tid == nil then return nil end
  if (shells or 0) < 1 then return nil end
  local ae = state and state._alarm_enemy
  return ae and ae.by and ae.by[tid] or nil
end

-- Pick the friendly pill worth heating against enemy tank `target`, or nil.
-- Deterministic: candidate ids are collected then table.sort-ed, so the scan
-- order never depends on pairs(); the winner is the lowest id among the
-- closest-to-the-enemy candidates (ties broken by id).
-- Emits one HEAT_PILL line per decision, with every factor that produced it,
-- unless `quiet` (the heat_pill_available ask from goal selection).
local function heat_pill_select(state, world, info, goal, target, now, tmx, tmy, los_fn, quiet)
  local pills = world.pills
  if not pills then return nil end

  local ids = {}
  for id in pairs(pills) do ids[#ids + 1] = id end
  table.sort(ids)

  local d_us_enemy   = heat_tdist(tmx, tmy, target.mx, target.my)
  -- C.SHELL_MODEL_RULES_ALL: the burst from the rules (off: 128 * sight).
  local fire_range_wu = KL.shell_travel(info.gunrange or 14, KL.all_on())
  local max_frac     = C.ATTACK_TANK_HEAT_MAX_FRAC or 0.75
  local min_hp       = C.ATTACK_TANK_HEAT_MIN_HP or 5
  local floor_mode   = (C.ATTACK_TANK_HEAT_CAP_MODE == "floor")
  local retry_ticks  = C.ATTACK_TANK_HEAT_RETRY_TICKS or 150
  local retry        = state._heat_pill_retry
  -- C.ATTACK_TANK_ALARM_ANY_SHELLS: `target` causes a friendly pill's alarm.
  local alarm_pid    = M.alarm_any_shells(state, target.id, info.shells)

  local best, best_d = nil, math.huge
  for _, id in ipairs(ids) do
    local p = pills[id]
    if p and p.owner == "friendly" and (p.health or 0) > 0 and not p.in_tank then
      local hp      = p.health or 0
      local anger   = p.anger or 0
      local d_pe    = heat_tdist(p.mx, p.my, target.mx, target.my)
      local pill_wx, pill_wy = U.m2w(p.mx), U.m2w(p.my)
      local d_wu    = U.wdist(info.tankx, info.tanky, pill_wx, pill_wy)
      local in_rng  = d_wu <= fire_range_wu
      -- need    = shells to reach PILLBOX_MAX_FIRERATE from where the anger
      --           proxy says this pill already is
      -- allowed = shells its remaining armour can afford
      -- shots   = what we will actually fire
      local need    = M.heat_pill_shots_needed(anger)
      local allowed = heat_allowed_shots(hp)
      local shots   = (need < allowed) and need or allowed
      local reason  = nil
      local los     = nil   -- nil = never tested (an earlier gate rejected first)
      local waived  = nil   -- ALARM_ANY_SHELLS: the alarmed pill id

      if d_pe >= d_us_enemy then
        reason = "not_closer"
      elseif not in_rng then
        reason = "out_of_range"
      elseif floor_mode and hp < min_hp then
        -- floor mode rejects only a pill already under the floor; a pill AT the
        -- floor is admitted and simply affords no shots (no_shots_needed).
        reason = "hp"
      elseif (not floor_mode) and allowed <= 0 then
        reason = "hp"
      elseif anger >= max_frac then
        reason = "already_hot"
      elseif shots <= 0 then
        reason = "no_shots_needed"
      elseif retry and retry[id] and (now - retry[id]) < retry_ticks then
        reason = "retry_wait"
      elseif (info.shells or 0) < shots + (C.SHELL_RESERVE or 0)
             and not alarm_pid then
        reason = "low_shells"
      else
        -- C.ATTACK_TANK_ALARM_ANY_SHELLS: the shells check was waived.
        if (info.shells or 0) < shots + (C.SHELL_RESERVE or 0) then
          waived = alarm_pid
        end
        los = los_fn(info, world, pill_wx, pill_wy, p.mx, p.my)
        if not los then reason = "no_los" end
      end

      if BRAIN_DEBUG_MODE and not quiet then
        -- One line per VERDICT CHANGE, not per tick. The gate is re-asked every
        -- tick of every attack_tank fight for every friendly pill, and a bot
        -- with a pill behind it printed the same `SKIP:not_closer` 447 times in
        -- one measured run. The verdict key carries everything the line reports
        -- a decision on, so any real change still prints. Logging only -- no
        -- decision reads this table.
        local seen = state._heat_pill_seen
        if not seen then seen = {}; state._heat_pill_seen = seen end
        local key = string.format("%s|%d|%d|%s|%s", tostring(reason), shots,
                                  allowed, tostring(los), tostring(waived))
        if seen[id] ~= key then
          seen[id] = key
          print2(string.format(
            "HEAT_PILL t=%d pill=#%s d_pill_enemy{%.1f} d_us_enemy{%.1f} range{%.1f/%.1f} los{%s} hp{%d/%d} anger{%.2f/%.2f} cap{%s} need{%d} allow{%d of %d} shots_needed{%d} -> %s%s",
            now, tostring(id), d_pe, d_us_enemy, d_wu / 256.0, fire_range_wu / 256.0,
            (los == nil) and "?" or tostring(los), hp, min_hp, anger, max_frac,
            floor_mode and "floor" or "proportional",
            need, allowed, HEAT_MAX_HITS, shots,
            reason and ("SKIP:" .. reason) or "ENTER",
            waived and string.format(" ALARM_ANY_SHELLS(pill#%s shells=%d<%d waived)",
                                     tostring(waived), info.shells or 0,
                                     shots + (C.SHELL_RESERVE or 0)) or ""))
        end
      end

      if not reason and d_pe < best_d then
        best_d = d_pe
        best   = { id = id, pill = p, shots = shots, d_pe = d_pe,
                   d_ue = d_us_enemy, hp = hp, anger = anger, d_wu = d_wu,
                   need = need, allowed = allowed }
      end
    end
  end
  return best
end

-- Could this bot heat a friendly pill at enemy tank `target` right now, or is
-- a volley already running? The same tests heat_pill_steer makes before it
-- starts a volley (no ghost, not afloat, heat_pill_select), asked quietly.
-- Read by goals.lua eval_attack_tank for C.ATTACK_TANK_PILL_HEAT_ONLY.
function M.heat_pill_available(state, world, info, target, now, tmx, tmy, los_fn)
  if not C.ATTACK_TANK_HEAT_PILL or not target or not los_fn then return false end
  if state._heat_active then return true end
  if target.ghost or info.inboat then return false end
  return heat_pill_select(state, world, info, nil, target, now,
                          tmx, tmy, los_fn, true) ~= nil
end

-- REAP AN ABANDONED VOLLEY.
-- The volley's bookkeeping lives on the GOAL table, but nothing tells us when
-- a goal is thrown away: a replan, or the enemy tank dying, simply hands the
-- next tick a different goal. The volley then evaporated with no HEAT_EXIT
-- line and, worse, no retry stamp -- so the next attack_tank could pick the
-- same pill and start over, and a measured early run did exactly that
-- (2 ENTERs, 213 HEAT_SHOT ticks, zero HEAT_EXITs).
--
-- So the ACTIVE volley is mirrored on `state`, which outlives any goal, and
-- this runs every tick from steering.M.steer whatever the goal is. If the
-- mirror no longer matches a live attack_tank volley on the current goal, the
-- volley is closed out properly: a HEAT_EXIT with the reason, and the retry
-- latch stamped exactly as the ordinary exits stamp it.
-- No new tunable: it reuses ATTACK_TANK_HEAT_RETRY_TICKS.
function M.heat_pill_reap(state, world, info, goal, now)
  local act = state._heat_active
  if not act then return end
  -- Still the same volley, on the same goal table, still an attack_tank? Then
  -- heat_pill_steer owns it and will emit its own exit.
  if goal and act.goal == goal and goal.kind == "attack_tank"
     and goal._heat_pid == act.pid then
    return
  end
  -- The same for a defend_pill alarm volley (C.DEFEND_ALARM_HEAT): the defend
  -- goal still holding it means M.defend_heat_steer owns the exit.
  if act.defend and goal and act.goal == goal and goal.kind == "defend_pill"
     and goal._heat_pid == act.pid then
    return
  end

  -- dead_support.lua (C.DEFEND_DEAD_SUPPORT / C.DEFEND_SWEEP_HEAT): its
  -- volley lives on state._ds_g, whatever the goal; it owns its exit.
  if act.ds and act.goal == state._ds_g and act.goal._heat_pid == act.pid then
    return
  end

  local pill  = world.pills and world.pills[act.pid] or nil
  local dead  = (not pill) or (pill.health or 0) <= 0
  local hits  = pill and ((act.hp0 or 0) - (pill.health or 0)) or 0
  local fired = (act.shells0 or 0) - (info.shells or 0)
  if BRAIN_DEBUG_MODE then
    print2(string.format(
      "HEAT_EXIT t=%d pill=#%s hits{%d/%d} need{%d} fired{%d} hp{%s} anger{%.2f} -> %s",
      now, tostring(act.pid), hits, act.shots or 0, act.need or 0, fired,
      pill and tostring(pill.health) or "gone",
      pill and (pill.anger or 0) or 0,
      dead and "target_dead" or "goal_lost"))
    if act.defend then
      print2(string.format(
        "DEFEND_HEAT_END t=%d pill#%s target=%s hits{%d/%d} fired{%d} why=%s",
        now, tostring(act.pid), act.defend, hits, act.shots or 0, fired,
        dead and "pill_gone" or "goal_lost"))
    end
  end
  state._heat_pill_retry = state._heat_pill_retry or {}
  state._heat_pill_retry[act.pid] = now
  state._heat_active = nil
  -- If the goal table itself survived (reused, or just no longer attack_tank),
  -- scrub its volley fields too so nothing downstream reads a stale volley.
  if goal and act.goal == goal then
    goal._heat_pid, goal._heat_shots, goal._heat_need = nil, nil, nil
    goal._heat_hp0, goal._heat_shells0, goal._heat_start = nil, nil, nil
    goal._heat_allow, goal._heat_hold = nil, nil
    goal._heat_flight, goal._heat_fire_tick = nil, nil
    if goal.substate == "heat_pill"
       or (goal._heat_sub and goal.substate == goal._heat_sub) then
      goal.substate = nil
    end
    goal._heat_sub, goal._heat_cap_why, goal._heat_role = nil, nil, nil
  end
end

-- Heat-pill executor.  Returns keys, taps while a volley is running (or
-- starting) so attack_tank holds fire on E for those few ticks; returns nil
-- when the fight should proceed normally.
--
-- CALLED FROM steering.lua's tank_combat_steer, AFTER both of its disengage
-- returns -- the pillbox-crossfire break-off (threat.pill_at(tmx,tmy) >=
-- C.TANK_COMBAT_DEFENDED_DANGER) and the armour/shells flee check.  Those
-- already `return` before this point, so a volley can never start or continue
-- on a tick the existing code has decided we must break off: that is the
-- "under fire, must evade" gate this reuses rather than inventing a new one.
--
-- los_fn is steering.lua's shot_path_clear -- the SAME reach-and-blocker test
-- the fight loop uses to decide whether a shell would land on its target.
--
-- The volley itself (continue / start) is shared with the defend_pill alarm
-- heat (M.defend_heat_steer, C.DEFEND_ALARM_HEAT) through heat_volley_continue
-- and heat_volley_start below; attack_tank's behaviour is unchanged.

-- ── Finish / abandon an in-flight volley ──────────────────────────────
-- Returns keys, taps while the volley runs.  When it ends it is closed out
-- here (HEAT_EXIT, retry stamp, goal fields cleared) and the return is
-- nil, done_reason, hits, fired.
-- goal._heat_cap_why (set only by the defend heat) names a volley cut short
-- of shots_needed by a cap other than health ("near_enemy_cap"); attack_tank
-- never sets it, so its exits read hp_cap / hp_floor / maxed exactly as before.
local function heat_volley_continue(state, world, info, goal, now, los_fn)
  local min_hp = C.ATTACK_TANK_HEAT_MIN_HP or 5
  local pid    = goal._heat_pid
  local pill   = pid and world.pills and world.pills[pid] or nil

  do
    local hits   = pill and ((goal._heat_hp0 or 0) - (pill.health or 0)) or 0
    local fired  = (goal._heat_shells0 or 0) - (info.shells or 0)
    local shots  = goal._heat_shots or 0
    local done   = nil

    -- SHELLS IN FLIGHT. Progress is counted in HITS -- the pill's observed
    -- armour drop -- but a shell takes 8 brain ticks per tile to get there
    -- (C.TANK_COMBAT_SHELL_SPEED, 32 WU per brain tick, against a 256 WU tile)
    -- while the tank reloads in about half that. Firing blind until `hits`
    -- catches up therefore overshoots by roughly one shell per 8 ticks of
    -- flight: a volley with PERFECT aim measured `hits{3/4} fired{6}` from
    -- ~7 tiles and aborted with a false `misses`, having missed nothing.
    -- So the trigger is allowed only `allow` shells (starting at shots_needed),
    -- and `allow` is raised by one -- up to the MAX_MISSES budget -- only after
    -- the shells already fired have had time to LAND and did not all register.
    -- That way a real miss is still retried and a slow shell never counts as
    -- one. `flight` is deliberately generous; MAX_TICKS bounds the whole thing.
    local allow  = goal._heat_allow or shots
    local flight = goal._heat_flight or 8
    if fired >= allow and hits < shots
       and (now - (goal._heat_fire_tick or now)) >= flight then
      if (allow - shots) < (C.ATTACK_TANK_HEAT_MAX_MISSES or 2) then
        allow = allow + 1
        goal._heat_allow = allow
        goal._heat_fire_tick = now   -- restart the landing clock for the retry
      end
    end
    goal._heat_allow = allow
    -- The trigger is held once we have `allow` shells fired or in the air.
    goal._heat_hold = (fired >= allow)
    if not pill or (pill.health or 0) <= 0 or pill.owner ~= "friendly"
       or pill.in_tank then
      done = "pill_gone"
    elseif hits >= shots then
      -- Which of the two ceilings actually stopped us? `maxed` means the pill
      -- is at PILLBOX_MAX_FIRERATE; otherwise its armour ran the volley short
      -- of that, named for the mode that did it (heat_allowed_shots).
      if shots < (goal._heat_need or shots) then
        done = goal._heat_cap_why
               or ((C.ATTACK_TANK_HEAT_CAP_MODE == "floor") and "hp_floor" or "hp_cap")
      else
        done = "maxed"
      end
    elseif C.ATTACK_TANK_HEAT_CAP_MODE == "floor"
           and (pill.health or 0) <= min_hp then
      -- floor mode, belt and braces: the entry allowance already counted the
      -- shots the floor permits, but the pill can lose armour to somebody ELSE
      -- mid-volley. Stop before the shot that would take it under the floor.
      done = "hp_floor"
    elseif fired >= allow + (C.ATTACK_TANK_HEAT_MAX_MISSES or 2) then
      done = "misses"
    elseif (info.shells or 0) <= (C.SHELL_RESERVE or 0) then
      done = "out_of_shells"
    elseif (now - (goal._heat_start or now)) >= (C.ATTACK_TANK_HEAT_MAX_TICKS or 150) then
      -- Hard ceiling on the whole sequence. Rotating onto the pill is the slow
      -- part -- a measured volley spent 39 of its 42 ticks getting aim_corr
      -- from +10 to +1 -- and if the tank is drifting, or the bearing keeps
      -- moving, `corr` can hover just outside the fire gate indefinitely. Left
      -- unbounded that is a tank standing next to its own pill not fighting.
      -- The volley is abandoned, the retry latch stamps, and the fight resumes.
      done = "timeout"
    end

    if not done then
      local pill_wx, pill_wy = U.m2w(pill.mx), U.m2w(pill.my)
      local d_wu = U.wdist(info.tankx, info.tanky, pill_wx, pill_wy)
      if d_wu > KL.shell_travel(info.gunrange or 14, KL.all_on()) then
        done = "out_of_range"
      elseif not los_fn(info, world, pill_wx, pill_wy, pill.mx, pill.my) then
        done = "lost_los"
      end
    end

    if done then
      if BRAIN_DEBUG_MODE then
        print2(string.format(
          "HEAT_EXIT t=%d pill=#%s hits{%d/%d} need{%d} fired{%d} hp{%s} anger{%.2f} -> %s",
          now, tostring(pid), hits, shots, goal._heat_need or shots, fired,
          pill and tostring(pill.health) or "gone",
          pill and (pill.anger or 0) or 0, done))
      end
      state._heat_pill_retry = state._heat_pill_retry or {}
      state._heat_pill_retry[pid] = now
      state._heat_active = nil          -- closed out here; nothing to reap
      goal._heat_pid, goal._heat_shots = nil, nil
      goal._heat_hp0, goal._heat_shells0, goal._heat_start = nil, nil, nil
      goal._heat_allow, goal._heat_hold = nil, nil
      goal._heat_flight, goal._heat_fire_tick = nil, nil
      goal._heat_need = nil
      if goal.substate == "heat_pill"
         or (goal._heat_sub and goal.substate == goal._heat_sub) then
        goal.substate = nil
      end
      goal._heat_sub, goal._heat_cap_why, goal._heat_role = nil, nil, nil
      return nil, done, hits, fired
    end

    return M.heat_pill_fire(state, world, info, goal, pill, pid, hits,
                            goal._heat_shots or 0, now)
  end
end

-- ── Start a volley on candidate `cand` ───────────────────────────────────
-- cand = { id, pill, shots, need, hp, d_wu } as heat_pill_select builds it.
-- `defend` (nil for attack_tank) is the defend-heat role label "D" / "N":
-- it rides on the state mirror so the reaper can print DEFEND_HEAT_END.
local function heat_volley_start(state, world, info, goal, cand, now, defend)
  goal._heat_pid     = cand.id
  goal._heat_shots   = cand.shots
  goal._heat_hp0     = cand.hp
  goal._heat_shells0 = info.shells or 0
  goal._heat_start   = now
  goal._heat_allow   = cand.shots
  goal._heat_need    = cand.need      -- shells to MAX heat, before the hp cap
  goal._heat_hold    = false
  goal._heat_fire_tick = now
  -- Brain ticks for one of our shells to reach the pill, plus a margin: a
  -- shell covers C.TANK_COMBAT_SHELL_SPEED (32) WU per brain tick and a tile
  -- is 256 WU, so 8 brain ticks per tile. This is the window the miss counter
  -- waits out before deciding a shell is never going to land.
  goal._heat_flight  = math.ceil((cand.d_wu or 0) / 256.0 * 8) + 4
  -- Stamp the retry latch on ENTER as well as on exit. The volley's state
  -- lives on the GOAL, so a replan that swaps the goal out mid-volley drops it
  -- silently -- no exit, no stamp -- and the next tick would select the same
  -- pill and start over, aiming forever without ever landing the hit that
  -- would raise anger past the already_hot gate. Stamping here bounds that:
  -- one attempt per pill per ATTACK_TANK_HEAT_RETRY_TICKS however the attempt
  -- ends. A normal exit re-stamps with the later tick.
  state._heat_pill_retry = state._heat_pill_retry or {}
  state._heat_pill_retry[cand.id] = now
  -- Mirror the volley on `state` so M.heat_pill_reap can close it out if this
  -- goal is replaced before it finishes (state outlives any goal table).
  state._heat_active = { pid = cand.id, goal = goal, shots = cand.shots,
                         need = cand.need, hp0 = cand.hp,
                         shells0 = info.shells or 0, defend = defend }
  return M.heat_pill_fire(state, world, info, goal, cand.pill, cand.id, 0,
                          cand.shots, now)
end

-- Heat-pill executor.  Returns keys, taps while a volley is running (or
-- starting) so attack_tank holds fire on E for those few ticks; returns nil
-- when the fight should proceed normally.  (Full notes above
-- heat_volley_continue.)
function M.heat_pill_steer(state, world, info, goal, target, now, tmx, tmy, los_fn)
  if not C.ATTACK_TANK_HEAT_PILL then return nil end
  if not target or not los_fn then return nil end

  if goal._heat_pid then
    local k, t = heat_volley_continue(state, world, info, goal, now, los_fn)
    if k then return k, t end
    return nil
  end

  -- ── Consider starting a volley ────────────────────────────────────────
  -- Heating pays only against an enemy that is actually THERE: a ghost is an
  -- extrapolation, and the pill would burn our armour and shells at nothing.
  -- (Same "live enemy" requirement the defend_pill heat gate applies through
  -- C.HEAT_REQUIRE_ENEMY_RANGE.)
  if target.ghost then return nil end
  -- Never start one afloat. heat_pill_fire brakes the tank and holds it still
  -- to aim, and a boated tank that stops is a boated tank that stays boated:
  -- a measured run opened a volley at brain tick 12 while still sitting on its
  -- spawn pond and spent 117 ticks firing from the water instead of coming
  -- ashore. Getting onto land is always the better use of those ticks.
  if info.inboat then return nil end

  local cand = heat_pill_select(state, world, info, goal, target, now,
                                tmx, tmy, los_fn)
  if not cand then return nil end
  return heat_volley_start(state, world, info, goal, cand, now, nil)
end

-- Aim at the pill and hold the trigger.  The engine's reload paces the
-- shots; we stop when the observed armour drop says enough of them landed.
function M.heat_pill_fire(state, world, info, goal, pill, pid, hits, shots, now)
  local keys, taps = 0, 0
  -- attack_tank: "heat_pill".  The defend alarm heat sets goal._heat_sub to
  -- "defend_heat_D" / "defend_heat_N" so the status line names the step.
  goal.substate = goal._heat_sub or "heat_pill"

  if info.gunrange < C.GUNSIGHT_MAX then keys = bit.bor(keys, KEY_MORERANGE) end
  if info.speed > 0 then keys = bit.bor(keys, KEY_SLOWER) end

  local aim_dir = U.aim_at_f(info.tankx / 256.0, info.tanky / 256.0,
                             pill.mx + 0.5, pill.my + 0.5)
  local corr = U.adiff(U.gun_angle(info), aim_dir)
  local h, t = U.aim_turn_bits(corr, 6, 1)
  keys = bit.bor(keys, h); taps = bit.bor(taps, t)

  -- Hold the trigger once `allow` shells are fired or still in the air, so the
  -- volley cannot overshoot while it waits for the hits to register.
  local shooting = (math.abs(corr) <= 1) and not goal._heat_hold
  if shooting and not U.fire_hold_block(state, C.FIRE_HOLD_TICKS) then
    keys = bit.bor(keys, KEY_SHOOT)
    goal._heat_fire_tick = now
    -- Refresh while firing (and through the shell's flight) so world.lua
    -- skips the under_attack stamp for HEAT_SELF_STAMP_TICKS: deliberately
    -- tickling our own pill must not read as an enemy siege to us or an ally.
    -- Exactly what defend_pill_steer does (steering.lua:1320).
    pill._heat_shot_tick = now
  end

  if BRAIN_DEBUG_MODE then
    print2(string.format(
      "HEAT_SHOT t=%d pill=#%s %d/%d anger=%.2f hp=%d corr=%+.0f fire=%s allow{%d} hold{%s}",
      now, tostring(pid), hits, shots, pill.anger or 0, pill.health or 0,
      corr, tostring(shooting), goal._heat_allow or shots,
      tostring(goal._heat_hold or false)))
  end

  if viz.is_on("attack_heat_pill_viz") then
    viz.circle("attack_heat_pill_viz", pill.mx + 0.5, pill.my + 0.5, 0.55,
               255, 140, 0, 230)
    viz.line("attack_heat_pill_viz", info.tankx / 256.0, info.tanky / 256.0,
             pill.mx + 0.5, pill.my + 0.5, 255, 140, 0, 160)
    viz.text("attack_heat_pill_viz", pill.mx + 0.5, pill.my - 0.6,
             string.format("HEAT %d/%d hp=%d a=%.2f", hits, shots,
                           pill.health or 0, pill.anger or 0),
             "center", 255, 140, 0, 255)
  end

  return keys, taps
end

-- =========================================================================
-- defend_pill alarm heat (C.DEFEND_ALARM_HEAT, Andrew Nov 18)
-- =========================================================================
-- While we hold an ALARM-mode defend_pill goal for pill D and enemy tank E
-- is at D, heat a friendly pill with the attack_tank volley machinery above
-- (heat_volley_start / heat_volley_continue / heat_pill_fire: the same hit
-- counting, miss allowance, MAX_TICKS ceiling, retry latch and
-- _heat_shot_tick self stamp).
--
-- ENGAGED (D is under fire now) =
--     an enemy hit on D inside DEFEND_ALARM_WINDOW_TICKS (alarm trigger 2a,
--     the same _alarm_hits ring defend_alarm_status counts)
--  OR a HOSTILE-labelled shell within HEAT_ALLY_SHELL_RADIUS of D this tick
--     (perception stamps D._hostile_shell_tick).
-- ENGAGED: D is never a target.  Only a NEIGHBOUR N (another friendly live
--   pill) with E inside N's firing range (C.PILL_FIRE_RANGE, euclidean tiles
--   pill -> E) can be heated.  No near-enemy cap.
-- NOT ENGAGED: D or a neighbour.  If any live enemy tank is within
--   DEFEND_HEAT_NEAR_ENEMY_TILES (euclidean) of the pill being heated, the
--   volley is capped at DEFEND_HEAT_NEAR_ENEMY_MAX_SHOTS (min with the
--   hp cap).
-- Every candidate also passes the attack_tank heat rules: in OUR gun range
-- now (so the volley never detours the defend trip), hp floor / proportional
-- cap (heat_allowed_shots), anger < ATTACK_TANK_HEAT_MAX_FRAC, shots > 0,
-- ATTACK_TANK_HEAT_RETRY_TICKS, shells >= shots + SHELL_RESERVE, clear LOS.
-- (The attack_tank test "pill closer to E than we are" is NOT applied.)
-- CHOICE: the candidate closest to E (euclidean tiles pill -> E); a tie goes
-- to the one with more shots allowed, then the lower pill id.
-- If D turns engaged mid-volley ON D, the volley is aborted at once.

-- Enemy-attributed hits on pill p inside the alarm window.  Same count as
-- goals.lua defend_alarm_hits (alarm trigger 2a).
local function dh_alarm_hits(p, now)
  local win  = C.DEFEND_ALARM_WINDOW_TICKS or 250
  local ring = p._alarm_hits
  local n = 0
  if ring then
    for i = 1, #ring do
      local age = now - (ring[i].t or 0)
      if age >= 0 and age <= win then n = n + 1 end
    end
  end
  return n
end

-- Is the defended pill D engaged?  Returns engaged, hits_in_window, shell_now.
function M.defend_heat_engaged(p, now)
  if not p then return false, 0, false end
  local n = dh_alarm_hits(p, now)
  local shell = (p._hostile_shell_tick ~= nil) and (p._hostile_shell_tick == now)
  return (n > 0) or shell, n, shell
end

-- E: the nearest LIVE hostile tank within DEFEND_ALARM_ENEMY_TILES of D
-- (alarm condition 1's rule: nearest wins, ties to the lower tank id).
function M.defend_heat_enemy(state, p)
  local r  = C.DEFEND_ALARM_ENEMY_TILES or 11
  local r2 = r * r
  local best, best_d2 = nil, nil
  for _, et in ipairs((state.perc and state.perc.enemy_tanks) or {}) do
    local dx, dy = (et.mx or 0) - p.mx, (et.my or 0) - p.my
    local d2 = dx * dx + dy * dy
    if d2 <= r2 and (best_d2 == nil or d2 < best_d2
                     or (d2 == best_d2 and (et.id or 0) < (best.id or 0))) then
      best, best_d2 = et, d2
    end
  end
  return best
end

-- Nearest live enemy tank (any, not only E) to pill p, euclidean tiles.
local function dh_nearest_enemy(state, p)
  local bd = nil
  for _, et in ipairs((state.perc and state.perc.enemy_tanks) or {}) do
    local d = heat_tdist(et.mx or 0, et.my or 0, p.mx, p.my)
    if bd == nil or d < bd then bd = d end
  end
  return bd
end

-- The candidate scan.  Pure apart from los_fn and the print2 lines (quiet
-- suppresses them), so test_defend_heat.lua drives it directly.
-- Returns best (or nil) and the rows table (one per friendly live pill).
-- opts (dead_support.lua, C.DEFEND_DEAD_SUPPORT / C.DEFEND_SWEEP_HEAT; nil =
-- the defend heat as before): no_near_cap = no near-enemy cap; any_role =
-- every pill is role "D" (no neighbour-range test: the caller judges cover).
function M.defend_heat_pick(state, world, info, d_id, E, engaged, now, los_fn, quiet, opts)
  local pills = world.pills
  if not pills or not E then return nil, {} end
  local ids = {}
  for id in pairs(pills) do ids[#ids + 1] = id end
  table.sort(ids)

  -- C.SHELL_MODEL_RULES_ALL: the burst from the rules (off: 128 * sight).
  local fire_range_wu = KL.shell_travel(info.gunrange or 14, KL.all_on())
  local pill_range    = C.PILL_FIRE_RANGE or 8
  local max_frac      = C.ATTACK_TANK_HEAT_MAX_FRAC or 0.75
  local min_hp        = C.ATTACK_TANK_HEAT_MIN_HP or 5
  local floor_mode    = (C.ATTACK_TANK_HEAT_CAP_MODE == "floor")
  local retry_ticks   = C.ATTACK_TANK_HEAT_RETRY_TICKS or 150
  local near_tiles    = C.DEFEND_HEAT_NEAR_ENEMY_TILES or 9
  local near_max      = C.DEFEND_HEAT_NEAR_ENEMY_MAX_SHOTS or 2
  local retry         = state._heat_pill_retry
  -- C.ATTACK_TANK_ALARM_ANY_SHELLS: E causes a friendly pill's alarm.
  local alarm_pid     = M.alarm_any_shells(state, E.id, info.shells)

  local rows, best = {}, nil
  for _, id in ipairs(ids) do
    local p = pills[id]
    if p and p.owner == "friendly" and (p.health or 0) > 0 and not p.in_tank then
      local role   = (id == d_id or (opts and opts.any_role)) and "D" or "N"
      local hp     = p.health or 0
      local anger  = p.anger or 0
      local d_pe   = heat_tdist(p.mx, p.my, E.mx or 0, E.my or 0)
      local pill_wx, pill_wy = U.m2w(p.mx), U.m2w(p.my)
      local d_wu   = U.wdist(info.tankx, info.tanky, pill_wx, pill_wy)
      local need   = M.heat_pill_shots_needed(anger)
      local allowed = heat_allowed_shots(hp)
      local base   = (need < allowed) and need or allowed
      local shots  = base
      local near_d = dh_nearest_enemy(state, p)
      local near_cap = false
      if not engaged and near_d and near_d <= near_tiles and shots > near_max
         and not (opts and opts.no_near_cap) then
        shots, near_cap = near_max, true
      end
      local reason, los, waived = nil, nil, nil
      if role == "D" and engaged then
        reason = "engaged_never_D"
      elseif role == "N" and d_pe > pill_range then
        reason = "enemy_out_of_pill_range"
      elseif d_wu > fire_range_wu then
        reason = "out_of_gun_range"
      elseif floor_mode and hp < min_hp then
        reason = "hp"
      elseif (not floor_mode) and allowed <= 0 then
        reason = "hp"
      elseif anger >= max_frac then
        reason = "already_hot"
      elseif shots <= 0 then
        reason = "no_shots_needed"
      elseif retry and retry[id] and (now - retry[id]) < retry_ticks then
        reason = "retry_wait"
      elseif (info.shells or 0) < shots + (C.SHELL_RESERVE or 0)
             and not alarm_pid then
        reason = "low_shells"
      else
        -- C.ATTACK_TANK_ALARM_ANY_SHELLS: the shells check was waived.
        if (info.shells or 0) < shots + (C.SHELL_RESERVE or 0) then
          waived = alarm_pid
        end
        los = los_fn(info, world, pill_wx, pill_wy, p.mx, p.my)
        if not los then reason = "no_los" end
      end
      local row = { id = id, pill = p, role = role, reason = reason, waived = waived,
                    shots = shots, need = need, allowed = allowed, base = base,
                    near_cap = near_cap, near_d = near_d, d_pe = d_pe,
                    d_wu = d_wu, hp = hp, anger = anger, los = los }
      rows[#rows + 1] = row

      if reason and BRAIN_DEBUG_MODE and not quiet then
        -- One line per verdict change per pill, like HEAT_PILL.
        local seen = state._defend_heat_seen
        if not seen then seen = {}; state._defend_heat_seen = seen end
        local key = string.format("%s|%s|%d|%s", reason, role, shots, tostring(los))
        if seen[id] ~= key then
          seen[id] = key
          print2(string.format(
            "DEFEND_HEAT_SKIP t=%d pill#%s target=%s why=%s engaged=%s d_pill_enemy{%.1f/%d} gun{%.1f/%.1f} hp{%d} anger{%.2f/%.2f} need{%d} hp_cap{%d} near_cap{%s} shots{%d} los{%s}",
            now, tostring(id), role, reason, tostring(engaged), d_pe, pill_range,
            d_wu / 256.0, fire_range_wu / 256.0, hp, anger, max_frac, need,
            allowed, near_cap and string.format("%d: enemy %.1f<=%d", near_max,
                                                near_d or -1, near_tiles) or "no",
            shots, (los == nil) and "?" or tostring(los)))
        end
      end

      if not reason then
        if not best or d_pe < best.d_pe
           or (d_pe == best.d_pe and shots > best.shots) then
          best = row      -- ids ascend, so an exact tie keeps the lower id
        end
      end
    end
  end
  return best, rows
end

-- Close out a defend volley without the HEAT_EXIT path (the engaged flip).
local function dh_abort(state, goal, now)
  local pid = goal._heat_pid
  if pid then
    state._heat_pill_retry = state._heat_pill_retry or {}
    state._heat_pill_retry[pid] = now
  end
  state._heat_active = nil
  goal._heat_pid, goal._heat_shots, goal._heat_need = nil, nil, nil
  goal._heat_hp0, goal._heat_shells0, goal._heat_start = nil, nil, nil
  goal._heat_allow, goal._heat_hold = nil, nil
  goal._heat_flight, goal._heat_fire_tick = nil, nil
  if goal._heat_sub and goal.substate == goal._heat_sub then goal.substate = nil end
  goal._heat_sub, goal._heat_cap_why, goal._heat_role = nil, nil, nil
end

-- Defend heat executor, called from steering.lua's defend_pill branch every
-- tick of an alarm-mode defend goal.  Returns keys, taps while a volley runs
-- (the tank stops and aims: the trip waits); nil lets travel go on.
function M.defend_heat_steer(state, world, info, goal, now, los_fn)
  if not C.DEFEND_ALARM_HEAT then return nil end
  -- C.DEFEND_DEAD_SUPPORT: a dead-pill defend heats the same way. D is dead,
  -- so it is never a row: only neighbours with E in their range.
  local dead_ok = C.DEFEND_DEAD_SUPPORT and C.DEFEND_DEAD_PILL and goal and goal.dead_pill
  if not goal or goal.kind ~= "defend_pill" or not (goal.alarm or dead_ok) or not los_fn then
    return nil
  end
  local d_id = goal.target_id
  local D = d_id and world.pills and world.pills[d_id] or nil
  local engaged, nh, shell = M.defend_heat_engaged(D, now)

  -- ── A volley is running ──
  if goal._heat_pid then
    if goal._heat_role == "D" and engaged then
      local pid = goal._heat_pid
      if BRAIN_DEBUG_MODE then
        print2(string.format(
          "DEFEND_HEAT_END t=%d pill#%s target=D why=engaged_flip hits_in_window{%d} hostile_shell_now{%s} -> abort volley on D",
          now, tostring(pid), nh, tostring(shell)))
      end
      dh_abort(state, goal, now)
      return nil
    end
    local role = goal._heat_role or "?"
    local pid  = goal._heat_pid
    local k, t, done, hits, fired = heat_volley_continue(state, world, info, goal, now, los_fn)
    if k then return k, t end
    if BRAIN_DEBUG_MODE then
      print2(string.format(
        "DEFEND_HEAT_END t=%d pill#%s target=%s why=%s hits{%s} fired{%s}",
        now, tostring(pid), role, tostring(done), tostring(hits), tostring(fired)))
    end
    return nil
  end

  -- ── Consider starting one ──
  local why = nil
  local E = D and M.defend_heat_enemy(state, D) or nil
  if not D or ((D.health or 0) <= 0 and not dead_ok) then why = "D_gone"
  elseif not E then why = "no_enemy"
  elseif E.ghost then why = "enemy_ghost"
  elseif info.inboat then why = "in_boat"
  end
  if why then
    if BRAIN_DEBUG_MODE and state._defend_heat_why ~= why then
      state._defend_heat_why = why
      print2(string.format("DEFEND_HEAT_SKIP t=%d defend pill#%s why=%s",
                           now, tostring(d_id), why))
    end
    return nil
  end
  -- An ALLIED D is never heated (the attack_tank rules heat friendly pills
  -- only); its neighbours still can be: pick() only sees friendly pills, so
  -- an allied d_id simply never matches a row.
  local best, rows = M.defend_heat_pick(state, world, info, d_id, E, engaged,
                                        now, los_fn, false)
  if not best then
    local w = (#rows == 0) and "no_friendly_pill" or "no_candidate"
    if BRAIN_DEBUG_MODE and state._defend_heat_why ~= w then
      state._defend_heat_why = w
      print2(string.format("DEFEND_HEAT_SKIP t=%d defend pill#%s why=%s engaged=%s rows=%d",
                           now, tostring(d_id), w, tostring(engaged), #rows))
    end
    return nil
  end
  state._defend_heat_why = nil
  if BRAIN_DEBUG_MODE then
    print2(string.format(
      "DEFEND_HEAT_START t=%d pill#%s target=%s defend=pill#%s enemy=#%s why=%s(hits_in_window{%d} hostile_shell_now{%s}) shots{%d} = min(need{%d} = %d - landed, hp_cap{%d} hp=%d %s, near_cap{%s}) anger{%.2f<%.2f} d_pill_enemy{%.1f} gun{%.1f}",
      now, tostring(best.id), best.role, tostring(d_id), tostring(E.id),
      engaged and "engaged" or "not_engaged", nh, tostring(shell),
      best.shots, best.need, HEAT_MAX_HITS, best.allowed, best.hp,
      (C.ATTACK_TANK_HEAT_CAP_MODE == "floor") and "floor" or "proportional",
      engaged and "off: engaged"
        or (best.near_cap and string.format("%d: enemy %.1f<=%d",
              C.DEFEND_HEAT_NEAR_ENEMY_MAX_SHOTS or 2, best.near_d or -1,
              C.DEFEND_HEAT_NEAR_ENEMY_TILES or 9)
            or string.format("none: nearest enemy %s>%d",
              best.near_d and string.format("%.1f", best.near_d) or "-",
              C.DEFEND_HEAT_NEAR_ENEMY_TILES or 9)),
      best.anger, C.ATTACK_TANK_HEAT_MAX_FRAC or 0.75, best.d_pe, best.d_wu / 256.0))
    if best.waived then
      print2(string.format(
        "ALARM_ANY_SHELLS t=%d defend_heat pill#%s enemy=#%s alarm=pill#%s shells=%d < shots{%d} + reserve{%d} waived",
        now, tostring(best.id), tostring(E.id), tostring(best.waived),
        info.shells or 0, best.shots, C.SHELL_RESERVE or 0))
    end
  end
  goal._heat_role    = best.role
  goal._heat_sub     = "defend_heat_" .. best.role
  -- A volley cut short of shots_needed by the near-enemy cap (not by health)
  -- ends "near_enemy_cap"; one cut by health keeps hp_cap / hp_floor.
  goal._heat_cap_why = (best.near_cap and best.shots < best.need) and "near_enemy_cap" or nil
  return heat_volley_start(state, world, info, goal, best, now, best.role)
end

-- dead_support.lua (C.DEFEND_DEAD_SUPPORT / C.DEFEND_SWEEP_HEAT) runs its
-- volleys through the same machinery.
M._heat_volley_start    = heat_volley_start
M._heat_volley_continue = heat_volley_continue
M._dh_abort             = dh_abort
M._heat_allowed_shots   = heat_allowed_shots

-- ── Peace list ("peace=1/3/4" init token, C.PEACE_*) ─────────────────────
-- A script can name seats this bot does not pick a fight with (Pillbox Tag:
-- every hunter lists the other hunters, so they all go for the holder). A
-- listed seat is skipped as a tank-combat target, a kill_lgm target and an
-- opportunistic shot, until it hurts this bot. Then it is a normal enemy for
-- C.PEACE_HOSTILE_TICKS. A cooldown of C.PEACE_COOLDOWN_TICKS follows, and
-- in it the seat is spared again even if it keeps shooting. The next hit
-- after the cooldown opens a new hostile window. Hits inside a window do not
-- extend it.
--
-- WHO HIT US: the engine gives no attacker id. A shell object does carry its
-- firer (ob.owner, 0xFF for a pill), so peace_update keeps the owner of the
-- NEAREST hostile shell within C.IMD_SHELLS_RADIUS_WU of the tank that is
-- flying towards it (a shell heading away cannot hit it). When armour
-- drops, the attacker is the owner kept at the last think (the shell that hit
-- is gone by the time we look), or this think's if the last think saw none.
-- Only that one owner is blamed, and only if it is on the list. That is a
-- guess, not the real attacker: the nearest inbound shell is not always the
-- one that hit. When the holder's shell (or a pill's, owner 0xFF) is the
-- nearest, a listed hunter's shell flying past does not count. When a listed
-- hunter's shell was the nearest at the last think, that hunter is blamed,
-- whoever really hit us.
--
-- With no list, or C.PEACE_ENABLED off, both helpers do nothing and touch no
-- state, so a bot without the token behaves exactly as before.

-- Is seat `pn` spared right now? `pn` is a player number (a tank's id, a
-- man's idnum).
function M.peace_spared(state, pn)
  local set = state.peace
  if not set or pn == nil or not set[pn] or not C.PEACE_ENABLED then return false end
  local hu = state._peace_hostile_until
  if hu and hu[pn] and (state.tick or 0) < hu[pn] then return false end
  return true
end

-- Once per think, after state.took_damage_this_tick is set.
function M.peace_update(state, info, now)
  local set = state.peace
  if not set or next(set) == nil or not C.PEACE_ENABLED then return end
  local nearest, best = nil, C.IMD_SHELLS_RADIUS_WU * C.IMD_SHELLS_RADIUS_WU
  for _, ob in ipairs(info.objects or {}) do
    if ob.type == OBJECT_SHOT and bit.band(ob.info or 0, OBJECT_HOSTILE) ~= 0 then
      local dx, dy = info.tankx - ob.x, info.tanky - ob.y
      local d2 = dx * dx + dy * dy
      local d = ob.direction or 0
      if d2 <= best and U.bsin(d) * dx - U.bcos(d) * dy > 0 then
        nearest, best = ob.owner, d2
      end
    end
  end
  if state.took_damage_this_tick then
    local pn = state._peace_nearest
    if pn == nil then pn = nearest end
    local cu = state._peace_cooldown_until or {}
    if pn ~= nil and set[pn] and now >= (cu[pn] or 0) then
      local hu = state._peace_hostile_until or {}
      state._peace_hostile_until, state._peace_cooldown_until = hu, cu
      hu[pn] = now + C.PEACE_HOSTILE_TICKS
      cu[pn] = hu[pn] + C.PEACE_COOLDOWN_TICKS
      log.event("peace_hostile", string.format("p%d hit us; enemy until %d, spared again until %d",
                                               pn, hu[pn], cu[pn]))
    end
  end
  state._peace_nearest = nearest
end

return M
--[[ REMOVED: position/aim/engage/curve_away/rush/disengage substates
  if goal.substate == "position" then
    if not goal.standoff_mx then
      goal.substate = "plan_position"
      return
    end
    local sdist = U.mdist(tmx, tmy, goal.standoff_mx, goal.standoff_my)
    if sdist <= 1 and info.speed <= 4 and not info.inboat then
      goal.substate = "aim"
      print(string.format(TAG .. " ATTACK: arrived at standoff (%d,%d)",
            goal.standoff_mx, goal.standoff_my))
      log.event("attack", "aim")
    end
    return
  end

  -- ══════════════════════════════════════════════════════════════════
  -- aim: stopped, turn to face pill, no shooting
  -- ══════════════════════════════════════════════════════════════════
  if goal.substate == "aim" then
    local aim_dir = U.aim_at(info.tankx, info.tanky, goal.wx, goal.wy)
    local corr = math.abs(U.adiff(U.gun_angle(info), aim_dir))
    local clear = PF.wall_hp_between(tmx, tmy, pmx, pmy) == 0
    if corr < 4 and clear then
      goal.substate = "engage"
      goal.engage_tick = now
      goal.engage_armour = info.armour
      goal.hits_taken = 0
      print(string.format(TAG .. " ATTACK: aimed, engaging pill@(%d,%d)", pmx, pmy))
      log.event("attack", "engage")
    end
    return
  end

  -- ══════════════════════════════════════════════════════════════════
  -- engage: fire at pill, monitor armour
  -- ══════════════════════════════════════════════════════════════════
  if goal.substate == "engage" then
    local hits = (goal.engage_armour or info.armour) - info.armour
    goal.hits_taken = hits

    if goal.engage_tick then
      local ticks_shooting = now - goal.engage_tick
      if ticks_shooting >= C.DRAIN_PROJECTION_MIN_TICKS and hits > 0 then
        local drain_rate = hits / ticks_shooting
        local pill_hp = pill and pill.health or 0
        local projected = info.armour - drain_rate * (pill_hp * C.TTK_TICKS_PER_HIT)
        if projected < C.ARMOUR_CRITICAL + C.DRAIN_ARMOUR_MARGIN then
          goal.substate = "disengage"
          print(string.format(TAG .. " ATTACK: drain disengage arm=%d proj=%.1f", info.armour, projected))
          return
        end
      end
    end

    if hits >= C.ATTACK_CURVE_AFTER_HITS then
      goal.substate = "curve_away"
      goal.curve_tick = now
      goal.curve_dir = (math.random() > 0.5) and 1 or -1
      print(string.format(TAG .. " ATTACK: curve_away after %d hits", hits))
      log.event("attack", "curve_away")
    end
    return
  end

  -- ══════════════════════════════════════════════════════════════════
  -- curve_away: evasive turn, then replan position
  -- ══════════════════════════════════════════════════════════════════
  if goal.substate == "curve_away" then
    if now - (goal.curve_tick or now) >= C.ATTACK_CURVE_TICKS then
      goal.substate = "plan_position"
      goal.standoff_mx = nil
      goal.standoff_my = nil
      print(TAG .. " ATTACK: curve done, replanning position")
      log.event("attack", "replan")
    end
    return
  end

  -- rush: pill dead, steering handles navigation
  if goal.substate == "rush" then return end

  -- disengage: clear goal
  if goal.substate == "disengage" then
    goal.kind = "none"
    state.pf.status = "idle"
    print(TAG .. " ATTACK: disengaged")
    return
  end

end

return M
--[[ REMOVED: old wall-shield, pill-place, and legacy attack substates
      goal.standoff_mx = smx; goal.standoff_my = smy
      goal.substate = smx and "approach" or "plan"
    end
    return
  end

  if goal.substate == "approach" then
    if not goal.standoff_mx then return end

    if goal.wall_shield and goal.wall_mx then
      -- Wall-shield approach: navigate to PREBUILD position (outside pill range)
      local pb_mx = goal.prebuild_mx or goal.standoff_mx
      local pb_my = goal.prebuild_my or goal.standoff_my
      local pbdist = U.mdist(tmx, tmy, pb_mx, pb_my)
      if pbdist <= C.ATTACK_ENGAGE_RADIUS and not info.inboat then
        goal.substate      = "ws_prebuild"
        goal.ws_build_tick = now
        goal.lgm_return_tick = nil
        print(string.format(TAG .. " WALL-SHIELD: arrived at prebuild (%d,%d), dispatching LGM to build wall@(%d,%d)",
              pb_mx, pb_my, goal.wall_mx, goal.wall_my))
        log.reason("attack_sub", {
          transition = "approach->ws_prebuild", pbdist = pbdist,
          prebuild_mx = pb_mx, prebuild_my = pb_my,
          wall_mx = goal.wall_mx, wall_my = goal.wall_my,
        })
      end
    else
      -- Normal approach: navigate to standoff, must stop before engaging
      local sdist   = U.mdist(tmx, tmy, goal.standoff_mx, goal.standoff_my)
      local pdist_w = U.wdist(info.tankx, info.tanky, goal.wx, goal.wy)
      local in_range  = pdist_w <= C.ATTACK_PILL_RANGE * 256
      local clear_los = PF.wall_hp_between(tmx, tmy, goal.mx, goal.my) == 0
      if sdist <= C.ATTACK_ENGAGE_RADIUS and in_range and clear_los
         and info.speed <= 4 and not info.inboat then
        goal.substate    = "engage"
        goal.engage_tick = now
        print(string.format(TAG .. " ATTACK: engage pill@(%d,%d) from (%d,%d)",
              goal.mx, goal.my, tmx, tmy))
        log.reason("attack_sub", {
          transition = "approach->engage", sdist = sdist,
          pill_x = goal.mx, pill_y = goal.my,
        })
      end
    end
    return
  end

  -- ── Wall-shield substates ───────────────────────────────────────────
  -- ws_prebuild: tank stopped OUTSIDE pill range, LGM dispatched to build wall
  -- ws_prewait:  wall built, LGM returning; tank still outside pill range
  -- ws_advance:  LGM safe in tank, wall up; tank advances to engagement standoff
  -- ws_engage:   at standoff, shooting through/past wall
  -- ws_retreat:  wall destroyed, tank retreating perpendicular to draw fire away
  -- ws_rebuild:  tank repositioned, LGM dispatched to rebuild wall

  if goal.substate == "ws_prebuild" then
    -- Wait for the wall to appear at the target tile
    local wtt = U.ttype(goal.wall_mx, goal.wall_my)
    if wtt == C.T_BUILDING or wtt == C.T_HALFBUILD then
      -- Wall is up — wait for LGM to return
      goal.substate = "ws_prewait"
      goal.ws_wait_tick = now
      goal.lgm_return_tick = nil
      print(string.format(TAG .. " WALL-SHIELD: wall built@(%d,%d), waiting for LGM return (outside range)",
            goal.wall_mx, goal.wall_my))
      log.reason("attack_sub", {
        transition = "ws_prebuild->ws_prewait",
        wall_mx = goal.wall_mx, wall_my = goal.wall_my,
      })
    elseif now - (goal.ws_build_tick or now) > 400 then
      -- Timeout: LGM failed to build, fall back to normal engage
      goal.substate = "engage"
      goal.engage_tick = now
      goal.wall_shield = false
      print(TAG .. " WALL-SHIELD: prebuild timeout, falling back to normal attack")
    end
    return
  end

  if goal.substate == "ws_prewait" then
    -- Wait for LGM to return to tank (tank still outside pill range)
    if info.man_status == C.LGM_INTANK then
      goal.lgm_return_tick = goal.lgm_return_tick or now
      local safe_ticks = now - goal.lgm_return_tick
      if safe_ticks >= C.WALL_SHIELD_LGM_SAFE_TICKS then
        goal.substate = "ws_advance"
        print(string.format(TAG .. " WALL-SHIELD: LGM safe, advancing to standoff (%d,%d) with wall@(%d,%d)",
              goal.standoff_mx, goal.standoff_my, goal.wall_mx, goal.wall_my))
        log.reason("attack_sub", {
          transition = "ws_prewait->ws_advance",
          standoff_mx = goal.standoff_mx, standoff_my = goal.standoff_my,
        })
      end
    else
      goal.lgm_return_tick = nil  -- LGM still out
    end
    return
  end

  if goal.substate == "ws_advance" then
    -- LGM safe in tank, wall already built — advance to engagement standoff
    local sdist   = U.mdist(tmx, tmy, goal.standoff_mx, goal.standoff_my)
    local pdist_w = U.wdist(info.tankx, info.tanky, goal.wx, goal.wy)
    local in_range = pdist_w <= C.ATTACK_PILL_RANGE * 256
    if sdist <= C.ATTACK_ENGAGE_RADIUS and in_range then
      goal.substate    = "ws_engage"
      goal.engage_tick = now
      goal.first_hit_tick = nil
      goal.last_armour = info.armour
      print(string.format(TAG .. " WALL-SHIELD: engaging pill@(%d,%d) with wall@(%d,%d)",
            goal.mx, goal.my, goal.wall_mx, goal.wall_my))
      log.reason("attack_sub", {
        transition = "ws_advance->ws_engage",
        wall_mx = goal.wall_mx, wall_my = goal.wall_my,
      })
    end
    -- If wall got destroyed during advance, retreat back
    local wtt = U.ttype(goal.wall_mx, goal.wall_my)
    if wtt ~= C.T_BUILDING and wtt ~= C.T_HALFBUILD then
      if (info.trees or 0) >= C.WALL_SHIELD_BUILD_COST then
        goal.substate = "ws_retreat"
        goal.ws_retreat_tick = now
        print(TAG .. " WALL-SHIELD: wall destroyed during advance, retreating to rebuild")
      else
        goal.substate = "engage"
        goal.engage_tick = now
        goal.wall_shield = false
        print(TAG .. " WALL-SHIELD: wall destroyed during advance, no trees, normal attack")
      end
    end
    return
  end

  if goal.substate == "ws_engage" then
    -- Shooting at pill with wall absorbing return fire.
    -- Check if wall is still intact
    local wtt = U.ttype(goal.wall_mx, goal.wall_my)
    local wall_intact = (wtt == C.T_BUILDING or wtt == C.T_HALFBUILD)

    if not wall_intact then
      -- Wall destroyed — retreat first, then rebuild
      if info.man_status == C.LGM_INTANK
         and (info.trees or 0) >= C.WALL_SHIELD_BUILD_COST then
        goal.substate = "ws_retreat"
        goal.ws_retreat_tick = now
        print(string.format(TAG .. " WALL-SHIELD: wall@(%d,%d) destroyed, retreating to rebuild",
              goal.wall_mx, goal.wall_my))
        log.reason("attack_sub", {
          transition = "ws_engage->ws_retreat",
          wall_mx = goal.wall_mx, wall_my = goal.wall_my,
          trees = info.trees,
        })
      else
        if (info.trees or 0) < C.WALL_SHIELD_BUILD_COST then
          goal.substate = "engage"
          goal.engage_tick = now
          goal.wall_shield = false
          print(TAG .. " WALL-SHIELD: out of trees, switching to normal attack")
        end
      end
      return
    end

    -- Disengage check — more lenient with wall-shield (wall absorbs shots)
    if info.armour <= C.ARMOUR_CRITICAL then
      goal.substate = "disengage"
      print(string.format(TAG .. " WALL-SHIELD: armour critical (%d), disengaging",
            info.armour))
      log.reason("attack_sub", {
        transition = "ws_engage->disengage",
        armour = info.armour,
      })
    end
    return
  end

  if goal.substate == "ws_retreat" then
    -- Tank retreating perpendicular to the pill->wall line to draw fire away.
    -- Once outside pill range, transition to ws_rebuild.
    local pdist_w = U.wdist(info.tankx, info.tanky, goal.wx, goal.wy)
    local outside_range = pdist_w > C.PILL_FIRE_RANGE * 256
    -- Also accept if we've been retreating long enough
    local retreat_time = now - (goal.ws_retreat_tick or now)
    if outside_range or retreat_time > 150 then
      goal.substate = "ws_rebuild"
      goal.ws_rebuild_tick = now
      goal.lgm_return_tick = nil
      print(string.format(TAG .. " WALL-SHIELD: retreated, dispatching LGM to rebuild wall@(%d,%d)",
            goal.wall_mx, goal.wall_my))
      log.reason("attack_sub", {
        transition = "ws_retreat->ws_rebuild",
        wall_mx = goal.wall_mx, wall_my = goal.wall_my,
        retreat_ticks = retreat_time,
      })
    end
    return
  end

  if goal.substate == "ws_rebuild" then
    -- Tank is repositioned outside pill range. LGM rebuilds the wall.
    local wtt = U.ttype(goal.wall_mx, goal.wall_my)
    if wtt == C.T_BUILDING or wtt == C.T_HALFBUILD then
      -- Wall rebuilt! Wait for LGM return
      goal.substate = "ws_prewait"
      goal.ws_wait_tick = now
      goal.lgm_return_tick = nil
      print(string.format(TAG .. " WALL-SHIELD: wall rebuilt@(%d,%d), waiting for LGM",
            goal.wall_mx, goal.wall_my))
      log.reason("attack_sub", {
        transition = "ws_rebuild->ws_prewait",
        wall_mx = goal.wall_mx, wall_my = goal.wall_my,
      })
    elseif now - (goal.ws_rebuild_tick or now) > 400 then
      goal.substate = "engage"
      goal.engage_tick = now
      goal.wall_shield = false
      print(TAG .. " WALL-SHIELD: rebuild timeout, falling back to normal attack")
    end
    return
  end

  -- ── Normal (non-wall-shield) engage ─────────────────────────────────

  if goal.substate == "engage" then
    if not goal.standoff_mx then return end
    local sdist   = U.rdist(tmx, tmy, goal.standoff_mx, goal.standoff_my)
    local tank_tt = U.ttype(tmx, tmy)
    local hazard  = (tank_tt == C.T_RIVER or tank_tt == C.T_DEEPSEA
                     or tank_tt == C.T_BUILDING or tank_tt == C.T_HALFBUILD)
    local min_time_met = (now - (goal.engage_tick or 0)) >= C.ATTACK_MIN_ENGAGE_TICKS

    -- Knocked too far or hazardous terrain → reposition
    if hazard or (sdist > C.ATTACK_REPOSITION_RADIUS and min_time_met) then
      goal.substate        = "reposition"
      goal.reposition_tick = now
      print(string.format(TAG .. " ATTACK: reposition pill@(%d,%d) sdist=%d hazard=%s",
            goal.mx, goal.my, sdist, tostring(hazard)))
      log.reason("attack_sub", {
        transition = "engage->reposition", sdist = sdist,
        hazard = hazard, tank_tt = tank_tt,
      })
      return
    end

    -- Time-under-fire based disengage.
    local pill = nil
    pill = M.find_pill_at(world, goal.mx, goal.my)
    local pill_anger = pill and (pill.anger or 0) or 0

    if not goal.first_hit_tick then
      if info.armour < (goal.last_armour or info.armour) then
        goal.first_hit_tick = now
        goal.engage_start_armour = goal.last_armour or info.armour
      end
    end
    goal.last_armour = info.armour

    if goal.first_hit_tick then
      local ticks_under_fire = now - goal.first_hit_tick
      local anger_scale = 1.0 - pill_anger * (1.0 - C.ENGAGE_ANGRY_FLEE_FACTOR)
      local esc_dx = tmx - goal.mx
      local esc_dy = tmy - goal.my
      local esc_len = math.max(1, math.sqrt(esc_dx * esc_dx + esc_dy * esc_dy))
      local escape_slow = false
      for step = 1, 3 do
        local ex = U.mclamp(math.floor(tmx + esc_dx / esc_len * step + 0.5))
        local ey = U.mclamp(math.floor(tmy + esc_dy / esc_len * step + 0.5))
        local ett = U.ttype(ex, ey)
        if ett == C.T_SWAMP or ett == C.T_RUBBLE or ett == C.T_CRATER
           or ett == C.T_RIVER or ett == C.T_DEEPSEA then
          escape_slow = true
          break
        end
      end
      local terrain_scale = escape_slow and 0.6 or 1.0
      local max_ticks = C.ENGAGE_MAX_INCOMING_TICKS * anger_scale * terrain_scale

      if ticks_under_fire >= max_ticks then
        goal.substate = "disengage"
        print(string.format(
          TAG .. " ATTACK: disengage pill@(%d,%d) fire=%d/%.0f anger=%.2f esc_slow=%s",
          goal.mx, goal.my, ticks_under_fire, max_ticks, pill_anger,
          tostring(escape_slow)))
        log.reason("attack_sub", {
          transition = "engage->disengage",
          ticks_under_fire = ticks_under_fire, max_ticks = max_ticks,
          pill_anger = pill_anger, escape_slow = escape_slow,
        })
        return
      end

      -- Feature 3: armour drain projection — disengage early if projected
      -- armour at kill time would be below the flee threshold
      if ticks_under_fire >= C.DRAIN_PROJECTION_MIN_TICKS then
        local armour_lost = (goal.engage_start_armour or info.armour) - info.armour
        if armour_lost > 0 then
          local drain_rate = armour_lost / ticks_under_fire
          local remaining_hp = pill and pill.health or 0
          local remaining_ttk = remaining_hp * C.TTK_TICKS_PER_HIT
          local projected_armour = info.armour - drain_rate * remaining_ttk
          local flee_with_margin = C.ARMOUR_CRITICAL + C.DRAIN_ARMOUR_MARGIN
          if projected_armour < flee_with_margin then
            goal.substate = "disengage"
            print(string.format(
              TAG .. " ATTACK: drain disengage pill@(%d,%d) arm=%d proj=%.1f drain=%.3f/tick rem_hp=%d",
              goal.mx, goal.my, info.armour, projected_armour, drain_rate, remaining_hp))
            log.reason("attack_sub", {
              transition = "engage->disengage(drain)",
              armour = info.armour, projected = projected_armour,
              drain_rate = drain_rate, remaining_hp = remaining_hp,
              remaining_ttk = remaining_ttk, threshold = flee_with_margin,
            })
            return
          end
        end
      end
    end
    return
  end

  if goal.substate == "disengage" then
    -- Disengage triggers the normal flee/refuel logic by clearing the
    -- attack goal.  The dynamic flee threshold in goal_selection will
    -- pick a base to retreat to.  Clear the capture objective so goal
    -- selection doesn't immediately re-attack.
    -- The capture objective is preserved — after refueling, the brain
    -- will re-engage the pill.  Only clear attack plan so it replans
    -- the standoff from the new position.
    state.pill_attack_plan = nil
    goal.kind = "none"
    goal.substate = nil
    print(TAG .. " ATTACK: disengaged — will refuel and re-engage")
    return
  end

  if goal.substate == "reposition" then
    -- Force replan of standoff position from current location
    local pill = nil
    pill = M.find_pill_at(world, goal.mx, goal.my)
    if pill then
      local pk = U.mkey(goal.mx, goal.my)
      state.pill_attack_plan = nil  -- force fresh computation
      local smx, smy = M.get_standoff(world, info, pk, pill, state)
      goal.standoff_mx = smx; goal.standoff_my = smy
      goal.substate = smx and "approach" or "plan"
      print(string.format(TAG .. " ATTACK: re-approach pill@(%d,%d) new standoff=(%s,%s)",
            goal.mx, goal.my, tostring(smx), tostring(smy)))
      log.reason("attack_sub", {
        transition = "reposition->approach",
        new_standoff_mx = smx, new_standoff_my = smy,
      })
    end
    return
  end
end

-- =========================================================================
-- Pill placement planner
-- =========================================================================

-- Pick the best position to place a friendly pill near a hostile target.
-- Mirrors pick_wall_shield: place 1 tile from the target on the approach
-- line, try ±30°/±60° rotations if that tile isn't valid.
-- Returns place_mx, place_my, deploy_mx, deploy_my, standoff_mx, standoff_my
-- or nil if no valid position found.
function M.pick_pill_placement(world, info, target_pill, state)
  local tmx = info.tankx >> 8
  local tmy = info.tanky >> 8
  local pmx, pmy = target_pill.mx, target_pill.my

  -- Direction from pill to tank (approach angle) — same as pick_wall_shield
  local dx = tmx - pmx
  local dy = tmy - pmy
  local len = math.sqrt(dx * dx + dy * dy)
  if len < 2 then return nil, nil, nil, nil, nil, nil end

  local ux, uy = dx / len, dy / len

  -- Try the primary angle and rotations of ±30°, ±60° — same as pick_wall_shield
  local angles = { 0, 0.52, -0.52, 1.05, -1.05 }
  for _, ang in ipairs(angles) do
    local cos_a = math.cos(ang)
    local sin_a = math.sin(ang)
    local rx = ux * cos_a - uy * sin_a
    local ry = ux * sin_a + uy * cos_a

    -- Placement tile: 1 tile from target in this direction (same as wall dist)
    local wmx = U.mclamp(math.floor(pmx + rx * C.WALL_SHIELD_WALL_DIST + 0.5))
    local wmy = U.mclamp(math.floor(pmy + ry * C.WALL_SHIELD_WALL_DIST + 0.5))

    -- Must be placeable land (no water, no existing pill/base)
    local wtt = U.ttype(wmx, wmy)
    local placeable = (wtt == C.T_GRASS or wtt == C.T_ROAD or wtt == C.T_RUBBLE
                       or wtt == C.T_SWAMP or wtt == C.T_CRATER or wtt == C.T_FOREST
                       or wtt == C.T_REFBASE)
    if not placeable then goto next_angle end
    if wmx == pmx and wmy == pmy then goto next_angle end
    if world.pill_at[wmy * 256 + wmx] then goto next_angle end
    if world.base_at[wmy * 256 + wmx] then goto next_angle end

    -- Standoff tile: offset angle so shells clear the placed pill — same as pick_wall_shield
    do
      local smx, smy = nil, nil
      local off_rad = math.rad(C.WALL_SHIELD_STANDOFF_ANGLE_OFFSET)
      local offsets = { off_rad, -off_rad, off_rad * 2, -off_rad * 2, 0 }
      for _, sdist in ipairs({ C.WALL_SHIELD_STANDOFF, C.WALL_SHIELD_STANDOFF - 1, C.WALL_SHIELD_STANDOFF + 1 }) do
        for _, off in ipairs(offsets) do
          local cos_o = math.cos(off)
          local sin_o = math.sin(off)
          local ox = rx * cos_o - ry * sin_o
          local oy = rx * sin_o + ry * cos_o
          local cx = U.mclamp(math.floor(pmx + ox * sdist + 0.5))
          local cy = U.mclamp(math.floor(pmy + oy * sdist + 0.5))
          local ctt = U.ttype(cx, cy)
          local cland = C.TERRAIN_COST_LAND[ctt] or 9999
          if cland < 9999 and not U.is_water(ctt) then
            -- LOS to target must NOT pass through placed pill tile
            local hits_pill = U.bresenham(cx, cy, pmx, pmy, function(lx, ly)
              if lx == wmx and ly == wmy then return true end
            end)
            if not hits_pill then
              local cd = math.sqrt((cx - pmx) * (cx - pmx) + (cy - pmy) * (cy - pmy))
              if cd <= C.ATTACK_PILL_RANGE then
                smx = cx; smy = cy
                break
              end
            end
          end
        end
        if smx then break end
      end
      if not smx then goto next_angle end

      -- Deploy position: outside pill range on the approach line — same as wall-shield prebuild
      local deploy_mx = U.mclamp(math.floor(pmx + rx * C.WALL_SHIELD_PREBUILD_STANDOFF + 0.5))
      local deploy_my = U.mclamp(math.floor(pmy + ry * C.WALL_SHIELD_PREBUILD_STANDOFF + 0.5))

      print(string.format(
        TAG .. " [PP] PLACEMENT PLAN: target@(%d,%d) place@(%d,%d) deploy@(%d,%d) standoff@(%d,%d)",
        pmx, pmy, wmx, wmy, deploy_mx, deploy_my, smx, smy))
      return wmx, wmy, deploy_mx, deploy_my, smx, smy
    end

    ::next_angle::
  end
  return nil, nil, nil, nil, nil, nil
end

-- Find the best friendly pill to pick up for placement.
-- Only considers dead friendly pills (health == 0) since alive pills can't be picked up.
-- Returns pill entry and pill_id, or nil if none available.
function M.pick_source_pill(world, info, state)
  if (info.carried_pills or 0) > 0 then
    return nil, nil  -- already carrying a pill
  end
  local tmx = info.tankx >> 8
  local tmy = info.tanky >> 8
  local best_cost = math.huge
  local best_pill, best_id = nil, nil
  local ammo = (info.shells or 0) + (info.mines or 0)
  for id, p in pairs(world.pills) do
    if p.owner == "friendly" and p.health == 0 then
      local c = cpf.estimate_cost(tmx, tmy, p.mx, p.my, info.inboat and 1 or 0)
      if c < best_cost then
        best_cost = c
        best_pill = p
        best_id = id
      end
    end
  end
  return best_pill, best_id
end

-- =========================================================================
-- Pill placement substate machine
-- =========================================================================
-- States: select_pill → pickup → navigate → dispatch → wait_place →
--         engage → collect_target → (chain back to select_pill)
-- Also:   engage → finish (placed pill died, continue shooting with tank)
--         engage/finish → disengage (armour critical)

function M.update_pill_place_substate(goal, state, world, info)
  if goal.kind ~= "pill_place" then return end

  if M.USE_PILLPLACE_BT then
    if not pillplace_bt then pillplace_bt = require("pillplace_bt") end
    pillplace_bt.tick(goal, state, world, info)
    return
  end

  -- ── Legacy FSM (kept as fallback) ─────────────────────────────────
  local tmx = info.tankx >> 8
  local tmy = info.tanky >> 8
  local now = state.tick

  if not goal.substate then
    goal.substate = "select_pill"
  end

  -- Look up target pill
  local target = M.find_pill_at(world, goal.mx, goal.my)

  -- Target dead in any substate → collect it
  if target and target.health == 0 and goal.substate ~= "collect_target"
     and goal.substate ~= "disengage" then
    goal.substate = "collect_target"
    goal.collect_tick = now
    print(string.format(TAG .. " [PP] target@(%d,%d) dead, collecting", goal.mx, goal.my))
    log.reason("pp_sub", { transition = goal.substate .. "->collect_target" })
    return
  end

  -- Target became friendly → done
  if target and target.owner == "friendly" then
    print(string.format(TAG .. " [PP] target@(%d,%d) is now friendly, done", goal.mx, goal.my))
    goal.kind = "none"
    goal.substate = nil
    return
  end

  -- ── select_pill ─────────────────────────────────────────────────────
  if goal.substate == "select_pill" then
    -- Already carrying a pill?
    if (info.carried_pills or 0) > 0 then
      -- Pick placement position for target
      if not target then
        goal.kind = "none"; goal.substate = nil
        print(TAG .. " [PP] select_pill: target not found, aborting")
        return
      end
      local pmx, pmy, dmx, dmy, smx, smy = M.pick_pill_placement(world, info, target, state)
      if not pmx then
        goal.kind = "none"; goal.substate = nil
        print(TAG .. " [PP] select_pill: no valid placement position, aborting")
        return
      end
      goal.place_mx    = pmx
      goal.place_my    = pmy
      goal.deploy_mx   = dmx
      goal.deploy_my   = dmy
      goal.standoff_mx = smx
      goal.standoff_my = smy
      goal.substate = "navigate"
      print(string.format(TAG .. " [PP] select_pill: have pill, navigate to deploy@(%d,%d) place@(%d,%d)", dmx, dmy, pmx, pmy))
      log.reason("pp_sub", { transition = "select_pill->navigate", place_mx = pmx, place_my = pmy, deploy_mx = dmx, deploy_my = dmy })
      return
    end

    -- Find a dead friendly pill to pick up
    local src_pill, src_id = M.pick_source_pill(world, info, state)
    if not src_pill then
      -- No pills available — can't do pill placement
      goal.kind = "none"; goal.substate = nil
      print(TAG .. " [PP] select_pill: no friendly pills to pick up, aborting")
      return
    end

    goal.source_mx = src_pill.mx
    goal.source_my = src_pill.my
    goal.source_id = src_id
    goal.substate = "pickup"
    print(string.format(TAG .. " [PP] select_pill: picking up dead pill#%s@(%d,%d)",
          tostring(src_id), src_pill.mx, src_pill.my))
    log.reason("pp_sub", {
      transition = "select_pill->pickup",
      source_id = src_id, source_mx = src_pill.mx, source_my = src_pill.my,
    })
    return
  end

  -- ── pickup ──────────────────────────────────────────────────────────
  if goal.substate == "pickup" then
    -- Drive to the dead friendly pill to pick it up
    if (info.carried_pills or 0) > 0 then
      -- Got it! Now select placement position
      goal.substate = "select_pill"  -- re-enter to compute placement
      print(TAG .. " [PP] pickup: pill picked up, selecting placement")
      return
    end
    -- Check the source pill is still there and dead
    local src = M.find_pill_at(world, goal.source_mx, goal.source_my)
    if not src or src.health > 0 or src.owner ~= "friendly" then
      -- Source pill gone or revived
      goal.substate = "select_pill"
      print(TAG .. " [PP] pickup: source pill no longer available, re-selecting")
      return
    end
    -- Navigation handled by steering; just monitor arrival
    return
  end

  -- ── navigate ────────────────────────────────────────────────────────
  if goal.substate == "navigate" then
    if not goal.place_mx then
      goal.substate = "select_pill"
      return
    end
    -- Check arrival: at deploy position (outside pill range)
    local nav_mx = goal.deploy_mx or goal.place_mx
    local nav_my = goal.deploy_my or goal.place_my
    local pdist = U.mdist(tmx, tmy, nav_mx, nav_my)
    if pdist <= C.ATTACK_ENGAGE_RADIUS and info.man_status == C.LGM_INTANK
       and (info.carried_pills or 0) > 0 and not info.inboat then
      goal.substate = "dispatch"
      goal.dispatch_tick = now
      print(string.format(TAG .. " [PP] navigate: arrived at deploy@(%d,%d), dispatching LGM to place@(%d,%d)",
            nav_mx, nav_my, goal.place_mx, goal.place_my))
      log.reason("pp_sub", {
        transition = "navigate->dispatch",
        deploy_mx = nav_mx, deploy_my = nav_my,
        place_mx = goal.place_mx, place_my = goal.place_my,
      })
    end
    return
  end

  -- ── dispatch ────────────────────────────────────────────────────────
  if goal.substate == "dispatch" then
    -- Builder handles the actual BUILDMODE_PBOX command.
    -- Transition to wait_place once LGM leaves the tank.
    if info.man_status ~= C.LGM_INTANK then
      goal.substate = "wait_place"
      goal.wait_tick = now
      print(TAG .. " [PP] dispatch: LGM dispatched, waiting for placement")
      log.reason("pp_sub", { transition = "dispatch->wait_place" })
    elseif now - (goal.dispatch_tick or now) > 50 then
      -- LGM didn't leave after 50 ticks — maybe can't build, retry
      goal.substate = "select_pill"
      print(TAG .. " [PP] dispatch: LGM didn't leave, re-selecting")
    end
    return
  end

  -- ── wait_place ──────────────────────────────────────────────────────
  if goal.substate == "wait_place" then
    -- Check if a friendly pill appeared at the placement position
    local placed = M.find_pill_at(world, goal.place_mx, goal.place_my)
    if placed and placed.owner == "friendly" and placed.health > 0 then
      goal.placed_mx = goal.place_mx
      goal.placed_my = goal.place_my
      goal.substate = "engage"
      goal.engage_tick = now
      goal.last_armour = info.armour
      print(string.format(TAG .. " [PP] wait_place: pill placed@(%d,%d) hp=%d, engaging target@(%d,%d)",
            goal.place_mx, goal.place_my, placed.health, goal.mx, goal.my))
      log.reason("pp_sub", {
        transition = "wait_place->engage",
        placed_mx = goal.place_mx, placed_my = goal.place_my,
        placed_hp = placed.health,
      })
      return
    end
    -- LGM returned without placing (died, blocked, etc.)
    if info.man_status == C.LGM_INTANK and now - (goal.wait_tick or now) > 50 then
      -- Check if we still have a pill
      if (info.carried_pills or 0) > 0 then
        goal.substate = "select_pill"  -- retry with different position
        print(TAG .. " [PP] wait_place: LGM returned, pill not placed, re-selecting")
      else
        -- LGM died and lost the pill
        goal.substate = "select_pill"
        print(TAG .. " [PP] wait_place: pill lost, re-selecting")
      end
      return
    end
    -- Timeout
    if now - (goal.wait_tick or now) > C.PILL_PLACE_TIMEOUT then
      goal.substate = "select_pill"
      print(TAG .. " [PP] wait_place: timeout, re-selecting")
      return
    end
    return
  end

  -- ── engage ──────────────────────────────────────────────────────────
  if goal.substate == "engage" then
    -- Armour critical → disengage
    if info.armour <= C.ARMOUR_CRITICAL then
      goal.substate = "disengage"
      print(string.format(TAG .. " [PP] engage: armour critical (%d), disengaging", info.armour))
      log.reason("pp_sub", { transition = "engage->disengage", armour = info.armour })
      return
    end

    -- Time-under-fire disengage: bail if taking sustained hits
    if not goal.engage_first_hit then
      if info.armour < (goal.last_armour or info.armour) then
        goal.engage_first_hit = now
      end
    end
    goal.last_armour = info.armour

    if goal.engage_first_hit then
      local ticks_under_fire = now - goal.engage_first_hit
      if ticks_under_fire >= C.ENGAGE_MAX_INCOMING_TICKS then
        goal.substate = "disengage"
        print(string.format(TAG .. " [PP] engage: under fire %d ticks, disengaging", ticks_under_fire))
        log.reason("pp_sub", {
          transition = "engage->disengage", ticks_under_fire = ticks_under_fire,
        })
        return
      end
    end

    -- Check placed pill health
    local placed = nil
    if goal.placed_mx then
      placed = M.find_pill_at(world, goal.placed_mx, goal.placed_my)
    end
    if placed and placed.owner == "friendly" and placed.health > 0 then
      -- Placed pill still fighting, continue engagement
    else
      -- Placed pill died or gone — continue shooting with tank alone
      goal.substate = "finish"
      goal.finish_tick = now
      print(string.format(TAG .. " [PP] engage: placed pill died, finishing target@(%d,%d) with tank fire",
            goal.mx, goal.my))
      log.reason("pp_sub", { transition = "engage->finish" })
      return
    end
    return
  end

  -- ── finish ──────────────────────────────────────────────────────────
  -- Placed pill died but target is still alive; continue with tank-only fire.
  -- Behaves like a normal attack_pill engage — disengage if armour gets low.
  if goal.substate == "finish" then
    if info.armour <= C.ARMOUR_CRITICAL then
      goal.substate = "disengage"
      print(string.format(TAG .. " [PP] finish: armour critical (%d), disengaging", info.armour))
      return
    end

    -- Time-under-fire based disengage (reuse attack constants)
    if not goal.first_hit_tick then
      if info.armour < (goal.last_armour or info.armour) then
        goal.first_hit_tick = now
      end
    end
    goal.last_armour = info.armour

    if goal.first_hit_tick then
      local ticks_under_fire = now - goal.first_hit_tick
      if ticks_under_fire >= C.ENGAGE_MAX_INCOMING_TICKS then
        goal.substate = "disengage"
        print(string.format(TAG .. " [PP] finish: under fire %d ticks, disengaging", ticks_under_fire))
        log.reason("pp_sub", {
          transition = "finish->disengage", ticks_under_fire = ticks_under_fire,
        })
        return
      end
    end
    return
  end

  -- ── collect_target ──────────────────────────────────────────────────
  if goal.substate == "collect_target" then
    -- Drive onto dead target pill
    local pdist = U.mdist(tmx, tmy, goal.mx, goal.my)
    if pdist <= 1 then
      -- Arrived — pill auto-picked up by tank
      -- Chain: immediately re-select next target
      print(string.format(TAG .. " [PP] collect: arrived at target@(%d,%d), chaining to next",
            goal.mx, goal.my))
      log.reason("pp_sub", { transition = "collect_target->done" })
      -- Clear goal to let goal selection pick the next target
      state.pill_attack_plan = nil
      goal.kind = "none"
      goal.substate = nil
    end
    return
  end

  -- ── disengage ───────────────────────────────────────────────────────
  if goal.substate == "disengage" then
    state.pill_attack_plan = nil
    goal.kind = "none"
    goal.substate = nil
    print(TAG .. " [PP] disengaged — will refuel and re-engage")
    return
  end
end
--]]
