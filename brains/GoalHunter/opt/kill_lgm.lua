local bit = require('bitcompat')
-- =========================================================================
-- GoalHunter/kill_lgm.lua — enemy LGM targeting helpers.
--
-- Pure math + per-LGM history tracking.  No viz, no I/O.  Used by:
--   * perception.lua  — updates velocity per enemy LGM each tick and
--                       stashes the lead-predicted aim point on the
--                       enemy_lgms[] entry so steering + fire both read
--                       a single source of truth.
--   * steering.lua    — kill_lgm block aims tank heading at the predicted
--                       tile (lateral lead).
--   * init.lua        — kill_lgm fire block reads the predicted aim and
--                       drives gunrange via KEY_MORERANGE/KEY_LESSRANGE.
--
-- LGMs die when a shell explodes within the engine's builder blast reach
-- of their position on non-solid terrain (lgm.c lgmBlastCatches: 128 wu,
-- MAP_SQUARE_MIDDLE, in this tree; the lgm_blast_shape rule where
-- U.lgm_open_blast_catches exists, 144 wu on the classic table), or on the
-- exact tile on solid terrain.
--
-- Predictor — tiers, picked per call:
--   0. dest_pill / dest_pill_lead (LGM_DEST_AIM) — his recent positions lie
--                  on one clean line that runs into a dead hostile pill
--                  (find_dest_pill).  Engine sim toward the PILL CENTRE,
--                  held there on arrival; an impact inside the pill tile
--                  snaps to its centre (tier dest_pill), else the lead
--                  point on the way in (dest_pill_lead).
--   1. dest_lock — 3 consecutive 10-tick velocity windows have matching
--                  direction, so the LGM is currently walking a straight
--                  line.  Project the ray to the map's outer box, run an
--                  engine-faithful sim toward that point.  Works for
--                  both outgoing and return walks: the dest doesn't need
--                  to be the real target tile, just somewhere in the
--                  right direction so the per-step angle is correct.
--   2. linear   — fallback: pos + v*T two-pass refit.  Used while the
--                  LGM is accelerating, turning, building (zero-v), or
--                  otherwise not yet showing 30 ticks of straight-line
--                  motion.
-- =========================================================================

local M = {}

local C = require("constants")
local U = require("util")

-- Velocity sampling window: 10 brain ticks.  Velocity = (cur_pos -
-- pos_10_ticks_ago) / 10.  Window is long enough to wash out 1-tick
-- position quantization jitter but short enough to track direction
-- changes within a few ticks.
local V_WINDOW_TICKS = 10

-- Phase detection.  We want THREE non-overlapping 10-tick windows of
-- matching velocity to confirm "LGM is walking straight" — that's 30
-- ticks (~0.6s @ 50Hz) of uninterrupted motion before we trust the
-- destination projection.  Samples retained = enough for that.
local NUM_WINDOWS_FOR_MATCH = 3
local V_HISTORY_TICKS = V_WINDOW_TICKS * NUM_WINDOWS_FOR_MATCH + 2

-- Matching tolerance between windows: same direction within ±MATCH_DEG
-- and magnitude within ±MATCH_MAG_FRAC of each other.  Loosened by
-- ~15% (deg 8→9.2, mag 0.25→0.29) so a wall-sliding LGM that wobbles
-- a tile or two still registers as "on the same straight-line path."
local MATCH_DEG       = 9.2
local MATCH_MAG_FRAC  = 0.29
-- Below this speed (wu a tick) a window counts as standing still.
local STILL_V         = 0.5

-- C.LGM_LEAD_STOP_RETURN: when a stand counts as a stop. An enemy man's
-- place comes in 16 wu steps (players.c playersGetBrainLgmsInRect:
-- lgmPixelX << TANK_SHIFT_RIGHT2), so a man who walks under 16 wu a tick on
-- an axis can show the same place for a tick or more while he walks: up to
-- ceil(16 / (speed x the larger axis part of his heading)) - 1 repeats. A
-- remote seat's snapshot can also repeat for D - 1 thinks (D = the measured
-- key delay, lgm_aim). A stand shorter than both is not a stop.
-- resume (2026-12-18): for the velocity window's restart, one repeat
-- (stood 0) never counts, whatever the measured speed. The speed is
-- measured from the same 16 wu steps, so it can read 16 or more on an axis
-- while he walks less. Arena lgm_return_snipe_C, man at (8, 14) wu a tick:
-- both axes repeat on one tick in 8; the measured 18.4 x 0.87 = 16.0 said
-- "no repeats", each repeat restarted the window just past it, and the
-- window, now without a repeat, read (9, 16): 14% fast, and kept the
-- measured speed at 18.4. The stop lead itself still counts stood 0.
local LGM_POS_STEP_WU = 16
local function stand_counts(h, stood, resume)
  local need = (h.sr_D or 1) - 1
  local ax = math.max(math.abs(h.sr_ux), math.abs(h.sr_uy)) * (h.sr_sp or 16)
  if ax > 0 then
    local rep_max = math.ceil(LGM_POS_STEP_WU / ax) - 1
    if rep_max > need then need = rep_max end
  end
  if resume and need < 1 then need = 1 end
  return stood >= need
end

-- Drop history entries we haven't seen for this many ticks.
local STALE_TICKS = 250  -- 5s @ 50 Hz

-- Splash tolerance for "good enough" range alignment.  Half a tile.
local SPLASH_WU = 128

-- Map bounds in wu (256 tiles × 256 wu/tile).
local MAP_WU = 256 * 256

-- --------------------------------------------------------------------------
-- Wall-sim helpers (resurrected from WIP_kill_lgm_wall_aware_predict.md,
-- but destination-driven this time).
-- --------------------------------------------------------------------------

local function man_speed_at(mx, my)
  local tt = U.ttype(mx, my)
  return C.MAN_SPEED[tt] or 0
end

local function is_blocked(mx, my)
  if not U.in_map(mx, my) then return true end
  return man_speed_at(mx, my) <= 0
end

-- --------------------------------------------------------------------------
-- M.project_to_edge(wx, wy, vx, vy) → dest_wx, dest_wy (clamped to map)
--
-- Cast a ray from (wx, wy) in direction (vx, vy) until it hits the map's
-- outer box (0..MAP_WU on each axis).  Returns the intersection point.
-- No tile-walking — pure parametric math.  When v is ~zero, returns the
-- start point unchanged (caller should fall back to linear predictor).
-- --------------------------------------------------------------------------
function M.project_to_edge(wx, wy, vx, vy)
  if math.abs(vx) < 1e-3 and math.abs(vy) < 1e-3 then
    return wx, wy
  end
  local tx = math.huge
  if vx > 0  then tx = (MAP_WU - wx) / vx
  elseif vx < 0  then tx = (0      - wx) / vx end
  local ty = math.huge
  if vy > 0  then ty = (MAP_WU - wy) / vy
  elseif vy < 0  then ty = (0      - wy) / vy end
  local t = math.min(tx, ty)
  return wx + vx * t, wy + vy * t
end

-- --------------------------------------------------------------------------
-- M.sim_forward_to_dest(lgm_wx, lgm_wy, dest_wx, dest_wy, T [, bless_mx, bless_my])
--   → end_wx, end_wy
--
-- Engine-faithful T-tick LGM simulation toward a fixed destination.
-- Mirrors lgm.c:668-730:
--   1. angle = utilCalcAngle(cur, dest)
--   2. (xAdd, yAdd) = v_max * (cos, sin)  [v_max from cur tile]
--   3. Try diagonal move; on blocked axis, slide along the other axis;
--      both blocked = stop.
--
-- Optional bless_mx/bless_my (LGM_DEST_AIM only; nil = the old sim exactly):
-- the tile the man was sent to.  lgmMoveAway walks him at
-- man_speed_refuel_base (16) while he stands on it and lets him step onto it
-- (a dead pill: pillsDeadPos -> terrain speed; the brain map only says
-- T_PILLBOX there, speed 0, so the plain sim would stall at its edge).  He
-- stops once within lgm_arrive_tolerance (LGM_MAX_GOAL, 16 wu) of the dest
-- on both axes (lgm.c:838), and the sim stops there too, AT the dest.
-- --------------------------------------------------------------------------
local LGM_ARRIVE_WU = 16  -- lgm.h LGM_MAX_GOAL; M.set_rules reads lgm_arrive_tolerance

function M.sim_forward_to_dest(lgm_wx, lgm_wy, dest_wx, dest_wy, T, bless_mx, bless_my)
  local wx, wy = lgm_wx, lgm_wy
  for _ = 1, T do
    local cur_mx = bit.rshift(math.floor(wx), 8)
    local cur_my = bit.rshift(math.floor(wy), 8)
    local v_max
    if bless_mx and cur_mx == bless_mx and cur_my == bless_my then
      v_max = C.MAN_SPEED_BLESSED
    else
      v_max = man_speed_at(cur_mx, cur_my)
    end
    if v_max <= 0 then break end
    local ddx = dest_wx - wx
    local ddy = dest_wy - wy
    local dist = math.sqrt(ddx * ddx + ddy * ddy)
    if dist < 1 then break end  -- arrived
    local svx = (ddx / dist) * v_max
    local svy = (ddy / dist) * v_max
    local nx = wx + svx
    local ny = wy + svy
    local new_mx = bit.rshift(math.floor(nx), 8)
    local new_my = bit.rshift(math.floor(ny), 8)
    local x_blocked = (new_mx ~= cur_mx)
                      and not (bless_mx and new_mx == bless_mx and cur_my == bless_my)
                      and is_blocked(new_mx, cur_my)
    local y_blocked = (new_my ~= cur_my)
                      and not (bless_mx and cur_mx == bless_mx and new_my == bless_my)
                      and is_blocked(cur_mx, new_my)
    if x_blocked and y_blocked then break end
    if not x_blocked then wx = nx end
    if not y_blocked then wy = ny end
    if bless_mx and math.abs(wx - dest_wx) <= LGM_ARRIVE_WU
                and math.abs(wy - dest_wy) <= LGM_ARRIVE_WU then
      return dest_wx, dest_wy
    end
  end
  return wx, wy
end

-- --------------------------------------------------------------------------
-- M.find_dest_pill(h, lgm, pills, tanks, now) -> pill, ray, reason
--
-- LGM_DEST_AIM: is the man walking a clean straight line at a dead hostile
-- pill (or, with LGM_DEST_LIVE_PILLS, a live hostile pill below full armour:
-- he walks to both to repair them)?  Reads the per-LGM history samples update_velocity keeps (one per
-- brain tick, 16-wu quantized positions).
--
--   pill   = { id, mx, my, cx, cy, along, perp, tol, health, live } or nil
--   ray    = the fitted heading, for the overlay and the logs:
--            { ax, ay (oldest sample in the window), ox, oy (newest = ray
--              origin), ux, uy (unit), len (wu), perp_wu, perp_tan,
--              speed } -- nil when no heading was accepted
--   reason = "lock" or why nothing was locked
--
-- A heading is accepted only when, over the last LGM_DEST_WINDOW_TICKS:
--   * there are >= LGM_DEST_MIN_SAMPLES samples
--   * every sample is within LGM_DEST_COLLINEAR_WU of the oldest->newest
--     chord                                                    (else zigzag)
--   * no sample falls more than LGM_DEST_BACKSTEP_WU behind the furthest one
--     before it, along the chord                          (else turned_back)
--   * speed over the window and over the last 4 ticks >= LGM_DEST_MIN_SPEED
--                                                              (else stopped)
--   * speed >= LGM_DEST_MIN_SPEED_FRAC x the mean terrain man-speed of the
--     tiles he stood on (engine slides along a blocked axis at a fraction of
--     it: stuck on a wall / water edge)                        (else sliding)
--   * his own tank (near_tank_idnum), if visible, is not ahead on the ray
--     within 1 tile of it (walking home, not to a job)       (else returning)
-- Then the nearest candidate pill whose centre is ahead of him, no further
-- than LGM_DEST_RAY_TILES along the ray, and within
-- max(LGM_DEST_PERP_WU, along * tan(LGM_DEST_PERP_DEG)) of it is the lock
-- (no pill -> no_pill).  A second candidate within 128 wu of the same depth
-- along the ray -> ambiguous, nothing locked.
-- --------------------------------------------------------------------------
local RECENT_TICKS   = 4     -- "still moving right now" check span
local RETURN_PERP_WU = 256   -- his tank this close to the ray, ahead = returning
local AMBIG_ALONG_WU = 128   -- two candidates this close in depth = ambiguous

-- LGM_DEST_PASS_THROUGH (wrong guess): the pill we locked last tick is not
-- his job if he walks on past its centre.  The engine stops him once he is
-- within LGM_ARRIVE_WU of his destination on both axes (lgm.c:838), so a man
-- still walking the same line more than LGM_ARRIVE_WU past the centre did not
-- stop there.  That pill goes into h.dest_passed (never locked again while he
-- keeps this heading) and the search goes on along the ray: the next pill on
-- the line, or no_pill (plain lead: he builds / does something further on).
-- While he is within LGM_ARRIVE_WU past the centre the old lock stays a
-- candidate (he may be arriving: the engine lets him stop up to 16 wu past).
-- h.dest_passed is cleared when his heading is lost (he stopped, turned,
-- zig-zagged, slid on a wall, walks home, or the history is warming): a new
-- walk is a new guess, and he may come back to a pill he walked through.
local HEADING_LOST = { warming = true, stopped = true, zigzag = true, turned_back = true,
                       sliding = true, returning = true, no_history = true }

local find_dest_pill_core

function M.find_dest_pill(h, lgm, pills, tanks, now)
  local dp, ray, why = find_dest_pill_core(h, lgm, pills, tanks, now)
  if h and HEADING_LOST[why] then h.dest_passed = nil end
  return dp, ray, why
end

find_dest_pill_core = function(h, lgm, pills, tanks, now)
  local samples = h and h.samples
  if not samples or #samples == 0 then return nil, nil, "no_history" end
  local first
  for i = 1, #samples do
    if (now - samples[i].tick) <= C.LGM_DEST_WINDOW_TICKS then first = i; break end
  end
  if not first or (#samples - first + 1) < C.LGM_DEST_MIN_SAMPLES then
    return nil, nil, "warming"
  end
  local a, b = samples[first], samples[#samples]
  local span = b.tick - a.tick
  local cdx, cdy = b.wx - a.wx, b.wy - a.wy
  local clen = math.sqrt(cdx * cdx + cdy * cdy)
  if span <= 0 then return nil, nil, "warming" end
  local speed = clen / span
  if speed < C.LGM_DEST_MIN_SPEED or clen < 1 then return nil, nil, "stopped" end
  local ux, uy = cdx / clen, cdy / clen

  local far_along = -math.huge
  for i = first, #samples do
    local s = samples[i]
    local rx, ry = s.wx - a.wx, s.wy - a.wy
    local along = rx * ux + ry * uy
    local perp  = math.abs(rx * uy - ry * ux)
    if perp > C.LGM_DEST_COLLINEAR_WU then return nil, nil, "zigzag" end
    if along < far_along - C.LGM_DEST_BACKSTEP_WU then return nil, nil, "turned_back" end
    if along > far_along then far_along = along end
  end

  -- Moving RIGHT NOW: the window can be straight and fast overall while the
  -- man stopped a few ticks ago (arrived, or walked into something).
  local r
  for i = #samples - 1, first, -1 do
    if (b.tick - samples[i].tick) >= RECENT_TICKS then r = samples[i]; break end
  end
  if r then
    local rdx, rdy = b.wx - r.wx, b.wy - r.wy
    if math.sqrt(rdx * rdx + rdy * rdy) / (b.tick - r.tick) < C.LGM_DEST_MIN_SPEED then
      return nil, nil, "stopped"
    end
  end

  if (C.LGM_DEST_MIN_SPEED_FRAC or 0) > 0 then
    local sum, n = 0, 0
    for i = first, #samples - 1 do
      local s = samples[i]
      local v = man_speed_at(bit.rshift(math.floor(s.wx), 8), bit.rshift(math.floor(s.wy), 8))
      if v > 0 then sum = sum + v; n = n + 1 end  -- 0 = pill/unknown tile: no opinion
    end
    if n > 0 and speed < C.LGM_DEST_MIN_SPEED_FRAC * (sum / n) then
      return nil, nil, "sliding"
    end
  end

  local ray = {
    ax = a.wx, ay = a.wy, ox = b.wx, oy = b.wy, ux = ux, uy = uy,
    len = C.LGM_DEST_RAY_TILES * 256,
    perp_wu = C.LGM_DEST_PERP_WU,
    perp_tan = math.tan(math.rad(C.LGM_DEST_PERP_DEG)),
    speed = speed,
  }

  -- His own tank on the ray ahead of him = "returning", also when a pill
  -- of the scan below lies on the ray before the tank (review round 2,
  -- 2026-12-08: the man walks past that pill on his way home; round 1 let
  -- the nearer pill win). With C.LGM_OWNER_BY_IDNUM the pass-through
  -- bookkeeping below still runs first (ret_along); off: at once.
  local ret_along
  if lgm and lgm.near_tank_idnum ~= nil and tanks then
    for _, t in ipairs(tanks) do
      if t.id == lgm.near_tank_idnum and t.wx and t.wy then
        local rx, ry = t.wx - b.wx, t.wy - b.wy
        local along = rx * ux + ry * uy
        if along > 0 and math.abs(rx * uy - ry * ux) <= RETURN_PERP_WU then
          if not C.LGM_OWNER_BY_IDNUM then return nil, ray, "returning" end
          ret_along = along
        end
        break
      end
    end
  end

  -- LGM_DEST_PASS_THROUGH: did he walk on past last tick's lock?
  local prev_id, passed
  if C.LGM_DEST_PASS_THROUGH and h then
    local prev = h.dest_pill
    if prev and prev.cx and prev.cy then
      local along = (prev.cx - b.wx) * ux + (prev.cy - b.wy) * uy
      if along < -LGM_ARRIVE_WU then
        h.dest_passed = h.dest_passed or {}
        h.dest_passed[prev.id] = { mx = prev.mx, my = prev.my, tick = now }
        h.dest_pass_id, h.dest_pass_tick = prev.id, now   -- perception logs it
      else
        prev_id = prev.id
      end
    end
    passed = h.dest_passed
  end

  local best, second
  for id, p in pairs(pills or {}) do
    -- Dead (armour 0), or with LGM_DEST_LIVE_PILLS live but below full
    -- armour: the engine refuses a repair walk to a full pill
    -- (lgm.c:460-462 LGM_PILL_NO_NEED_REPAIR), so a full pill is never his job.
    local hp = p.health or 1
    if (hp == 0 or (C.LGM_DEST_LIVE_PILLS and hp > 0 and hp < C.PILLS_MAX_HEALTH))
       and p.owner == "hostile"
       and not (p.in_tank or p.carrier or p._synth_carry)
       and not (passed and passed[id]) then
      local cx, cy = p.mx * 256 + 128, p.my * 256 + 128
      local rx, ry = cx - b.wx, cy - b.wy
      local along = rx * ux + ry * uy
      -- LGM_DEST_PASS_THROUGH: last tick's lock stays a candidate up to
      -- LGM_ARRIVE_WU past its centre (he may be arriving there).
      local ahead
      if id == prev_id then ahead = along >= -LGM_ARRIVE_WU else ahead = along > 0 end
      if ahead and along <= ray.len then
        local perp = math.abs(rx * uy - ry * ux)
        local tol = math.max(ray.perp_wu, along * ray.perp_tan)
        if perp <= tol then
          local c = { id = id, mx = p.mx, my = p.my, cx = cx, cy = cy,
                      along = along, perp = perp, tol = tol,
                      health = hp, live = hp > 0 }
          -- Order by depth, ties by id: pairs() order must not decide.
          if not best or along < best.along
             or (along == best.along and id < best.id) then
            best, second = c, best
          elseif not second or along < second.along
                 or (along == second.along and id < second.id) then
            second = c
          end
        end
      end
    end
  end
  if ret_along then return nil, ray, "returning" end
  if not best then return nil, ray, "no_pill" end
  if second and (second.along - best.along) < AMBIG_ALONG_WU then
    return nil, ray, "ambiguous"
  end
  return best, ray, "lock"
end

-- --------------------------------------------------------------------------
-- Velocity tracking + 3-window straight-line detection
-- --------------------------------------------------------------------------

-- Inspect samples; return v1, v2, v3 = three non-overlapping 10-tick
-- window velocities (latest first), or nil if not enough history.
local function three_window_velocities(samples, now)
  local function find_sample_at_least_age(min_age)
    -- Latest sample whose age is >= min_age.
    for i = #samples, 1, -1 do
      if (now - samples[i].tick) >= min_age then return samples[i] end
    end
    return nil
  end
  local cur = samples[#samples]
  local s10 = find_sample_at_least_age(V_WINDOW_TICKS)
  local s20 = find_sample_at_least_age(V_WINDOW_TICKS * 2)
  local s30 = find_sample_at_least_age(V_WINDOW_TICKS * 3)
  if not (cur and s10 and s20 and s30) then return nil end
  local function vel(a, b)
    local dt = a.tick - b.tick
    if dt <= 0 then return 0, 0, 0 end
    local vx = (a.wx - b.wx) / dt
    local vy = (a.wy - b.wy) / dt
    return vx, vy, dt
  end
  local v1x, v1y = vel(cur, s10)
  local v2x, v2y = vel(s10, s20)
  local v3x, v3y = vel(s20, s30)
  return v1x, v1y, v2x, v2y, v3x, v3y
end

-- Returns (matched, fail_reason_string, ang_deg, mag_ratio).
-- ang_deg is the angle between v1 and v2 (degrees); mag_ratio is
-- larger/smaller magnitude.  Surfaces diagnostic info to the viz.
local function vels_match_diag(v1x, v1y, v2x, v2y)
  local m1 = math.sqrt(v1x * v1x + v1y * v1y)
  local m2 = math.sqrt(v2x * v2x + v2y * v2y)
  if m1 < STILL_V or m2 < STILL_V then
    return false, "still", 0.0, 0.0
  end
  local mhi, mlo = math.max(m1, m2), math.min(m1, m2)
  local mag_ratio = mhi / math.max(mlo, 0.001)
  local cos_dot = (v1x * v2x + v1y * v2y) / (m1 * m2)
  if cos_dot >  1 then cos_dot =  1 end
  if cos_dot < -1 then cos_dot = -1 end
  local ang_deg = math.deg(math.acos(cos_dot))
  if mlo < mhi * (1 - MATCH_MAG_FRAC) then
    return false, "accel", ang_deg, mag_ratio
  end
  if ang_deg > MATCH_DEG then
    return false, "turn", ang_deg, mag_ratio
  end
  return true, "match", ang_deg, mag_ratio
end

-- --------------------------------------------------------------------------
-- M.update_velocity(state, lgm, now) → vx, vy
--
-- Maintains per-LGM history.  Each tick:
--   1. Append a (wx, wy, tick) sample; trim entries beyond
--      V_HISTORY_TICKS old.
--   2. Compute the latest 10-tick velocity (cur_pos − oldest_in_window) / dt.
--   3. Check the last three 10-tick windows: if all three agree on
--      direction (within MATCH_DEG) and magnitude (within MATCH_MAG_FRAC),
--      the LGM is currently walking a straight line — project the ray
--      from its current pos to the map's outer box and stash as
--      h.dest_wx/wy / h.dest_locked.
--   4. If the windows DON'T agree (LGM accelerating, turning, building,
--      etc.), unlock — predictor falls back to linear.
--
-- That's it.  No phase tracking, no exit-detection, no
-- build-detection, no divergence accounting.  The 3-window match is
-- the single signal that we have enough straight-line motion to trust
-- a destination-driven engine sim; everything else falls to linear.
-- --------------------------------------------------------------------------
function M.update_velocity(state, lgm, now)
  if not lgm.idnum then
    return lgm.vx or 0, lgm.vy or 0
  end
  state._enemy_lgm_history = state._enemy_lgm_history or {}
  local hist = state._enemy_lgm_history
  local h = hist[lgm.idnum]
  if not h then
    h = {
      samples = { { wx = lgm.wx, wy = lgm.wy, tick = now } },
      last_tick = now,
      v_ema_x = lgm.vx or 0, v_ema_y = lgm.vy or 0,
      dest_wx = nil, dest_wy = nil, dest_locked = false,
    }
    hist[lgm.idnum] = h
    return h.v_ema_x, h.v_ema_y
  end

  -- Teleport detector: max legit per-tick LGM motion is v_max = 16 wu
  -- per axis (lgm.c:686 calls utilCalcDistance with speed ≤ 16).  An
  -- axis delta > 16 means the engine just moved the LGM
  -- non-continuously: tank queued multiple LGM jobs so it returned
  -- home then immediately got dispatched out again between our
  -- brain-tick observations, or the engine otherwise teleported it.
  -- The pre-jump samples must NOT influence post-jump velocity, so we
  -- full-reset the history.
  --
  -- 2026-11-21 (C.LGM_TELEPORT_REPEAT_VIEW): a remote seat's snapshot can
  -- show the man at the same place for n thinks and then the walk of all n
  -- at once (session 20261121_195017_5, tick 42155: same place, then +32).
  -- That is a walk, not a jump: allow 16 wu per think since his place last
  -- changed, and keep the velocity. The count stops at LGM_AIM_DELAY_MAX
  -- (the server's rewind cap): a man who stood still longer and then jumps
  -- far was really moved (a new job from his tank).
  local samples = h.samples
  local prev = samples[#samples]
  if prev then
    local dwx = math.abs(lgm.wx - prev.wx)
    local dwy = math.abs(lgm.wy - prev.wy)
    local lim = 16
    if C.LGM_TELEPORT_REPEAT_VIEW then
      local since = now - (h.pos_change_tick or prev.tick)
      local cap = C.LGM_AIM_DELAY_MAX or 14
      if since > cap then since = cap end
      if since > 1 then lim = 16 * since end
    end
    if dwx ~= 0 or dwy ~= 0 then h.pos_change_tick = now end
    if dwx > lim or dwy > lim then
      h.samples = { { wx = lgm.wx, wy = lgm.wy, tick = now } }
      h.dest_wx, h.dest_wy = nil, nil
      h.dest_locked = false
      h.v_ema_x, h.v_ema_y = 0.0, 0.0
      h.sr_stop_tick, h.sr_ux, h.sr_uy, h.sr_sp = nil, nil, nil, nil   -- LGM_LEAD_STOP_RETURN
      h.sr_resume_tick = nil
      h.last_tick = now
      h.lock_status = string.format("RESET teleport Δ=(%d,%d)", dwx, dwy)
      return 0.0, 0.0
    end
  end
  samples[#samples + 1] = { wx = lgm.wx, wy = lgm.wy, tick = now }
  while samples[1] and (now - samples[1].tick) > V_HISTORY_TICKS do
    if samples[2] and (now - samples[2].tick) >= V_HISTORY_TICKS then
      table.remove(samples, 1)
    else
      break
    end
  end

  -- C.LGM_LEAD_STOP_RETURN: he moves again after a stop that counted. The
  -- normal lead takes over at once, with the velocity of the new walk: the
  -- window starts at his last standing sample, not 10 ticks back in the
  -- stand (that velocity is a fraction of his walk for 10 ticks).
  if C.LGM_LEAD_STOP_RETURN and prev and (lgm.wx ~= prev.wx or lgm.wy ~= prev.wy) then
    if h.sr_stop_tick and h.sr_ux and stand_counts(h, prev.tick - h.sr_stop_tick, true) then
      h.sr_resume_tick = prev.tick
    end
    h.sr_stop_tick = nil
  end
  local oldest_in_window
  local resume = C.LGM_LEAD_STOP_RETURN and h.sr_resume_tick
  if resume and now - resume < V_WINDOW_TICKS then
    for i = 1, #samples do
      if samples[i].tick == resume then oldest_in_window = samples[i]; break end
    end
  end
  if not oldest_in_window then
    for i = 1, #samples do
      if (now - samples[i].tick) <= V_WINDOW_TICKS then
        oldest_in_window = samples[i]; break
      end
    end
  end
  oldest_in_window = oldest_in_window or samples[1]
  local dt = now - oldest_in_window.tick
  if dt > 0 then
    h.v_ema_x = (lgm.wx - oldest_in_window.wx) / dt
    h.v_ema_y = (lgm.wy - oldest_in_window.wy) / dt
  end

  -- C.LGM_LEAD_STOP_RETURN: the walk heading, and the tick he stopped
  -- after a walk (stop_return_lead below). Knob off: nothing is written.
  if C.LGM_LEAD_STOP_RETURN and prev then
    if lgm.wx ~= prev.wx or lgm.wy ~= prev.wy then
      local sp = math.sqrt(h.v_ema_x * h.v_ema_x + h.v_ema_y * h.v_ema_y)
      if sp >= STILL_V then
        h.sr_ux, h.sr_uy, h.sr_sp = h.v_ema_x / sp, h.v_ema_y / sp, sp
      end
    elseif h.sr_ux and not h.sr_stop_tick then
      -- Not moved since prev: his last step was at prev.tick or before, so
      -- prev.tick + 1 is the first tick he stood (now, one sample a tick).
      h.sr_stop_tick = prev.tick + 1
    end
    -- The measured key delay (lgm_aim): with D > 1 a snapshot can repeat
    -- for a think or two while he walks (LGM_TELEPORT_REPEAT_VIEW), so a
    -- stop counts only once he has stood D - 1 more ticks.
    h.sr_D = require("lgm_aim").delay(state)
  end

  local v1x, v1y, v2x, v2y, v3x, v3y = three_window_velocities(samples, now)
  if not v1x then
    -- Not enough history yet.  Show how close we are to having three
    -- windows of samples (need 30 ticks).
    local oldest_age = (#samples > 0) and (now - samples[1].tick) or 0
    h.dest_wx, h.dest_wy = nil, nil
    h.dest_locked = false
    h.lock_status = string.format("warming %d/%d ticks", oldest_age, V_WINDOW_TICKS * 3)
  else
    local ok12, why12, ang12, mag12 = vels_match_diag(v1x, v1y, v2x, v2y)
    local ok23, why23, ang23, mag23 = vels_match_diag(v2x, v2y, v3x, v3y)
    if ok12 and ok23 then
      h.dest_wx, h.dest_wy = M.project_to_edge(lgm.wx, lgm.wy, v1x, v1y)
      h.dest_locked = true
      h.lock_status = string.format("LOCK Δ=%.0f° mag=%.2fx",
                                    math.max(ang12, ang23),
                                    math.max(mag12, mag23))
    else
      h.dest_wx, h.dest_wy = nil, nil
      h.dest_locked = false
      -- Surface whichever pair failed worst.
      local why  = ok12 and why23 or why12
      local ang  = ok12 and ang23 or ang12
      local mag  = ok12 and mag23 or mag12
      if why == "still" then
        h.lock_status = "still (|v|<0.5)"
      elseif why == "accel" then
        h.lock_status = string.format("accel mag=%.2fx (>%.2fx)",
                                      mag, 1.0 / (1.0 - MATCH_MAG_FRAC))
      elseif why == "turn" then
        h.lock_status = string.format("turn Δ=%.0f° (>%.0f°)", ang, MATCH_DEG)
      else
        h.lock_status = why or "?"
      end
    end
  end

  h.last_tick = now
  return h.v_ema_x, h.v_ema_y
end

-- --------------------------------------------------------------------------
-- M.purge_killed(state, kill_wx, kill_wy, tol_wu) — drop any history
-- whose last-seen position is within tol_wu of (kill_wx, kill_wy).
-- Called by perception when a hostile parachute is observed (the
-- engine spawns one at the dying LGM's position); without this the
-- engine's respawn of the same idnum after the death-then-rebirth
-- would inherit the previous life's samples / dest, producing bogus
-- predictions for the freshly-parachuted LGM.
-- --------------------------------------------------------------------------
function M.purge_killed(state, kill_wx, kill_wy, tol_wu)
  local hist = state._enemy_lgm_history
  if not hist then return end
  tol_wu = tol_wu or 384  -- 1.5 tiles
  for idnum, h in pairs(hist) do
    local samples = h.samples
    local last = samples and samples[#samples]
    if last then
      local d = math.abs(last.wx - kill_wx) + math.abs(last.wy - kill_wy)
      if d <= tol_wu then
        hist[idnum] = nil
      end
    end
  end
end

-- --------------------------------------------------------------------------
-- M.purge_stale(state, now, visible_lgms) — drop history for any LGM
-- not in the current frame's visible list, plus a fallback STALE_TICKS
-- catch-all for entries that somehow lingered.
--
-- An LGM disappearing from perception (went into its tank, died, walked
-- off screen, fog re-occluded it) needs to clear its history
-- IMMEDIATELY — otherwise a re-acquisition with the same idnum would
-- bleed in the previous trip's samples / phase / dest, producing
-- bogus predictions for the new walk.  `visible_lgms` is the perc
-- enemy_lgms array we just finished populating; anything not in it
-- gets dropped this tick.
-- --------------------------------------------------------------------------
function M.purge_stale(state, now, visible_lgms)
  local hist = state._enemy_lgm_history
  if not hist then return end
  local visible_set
  if visible_lgms then
    visible_set = {}
    for _, lgm in ipairs(visible_lgms) do
      if lgm.idnum then visible_set[lgm.idnum] = true end
    end
  end
  for idnum, h in pairs(hist) do
    if (visible_set and not visible_set[idnum])
       or (now - h.last_tick > STALE_TICKS) then
      hist[idnum] = nil
    end
  end
end

-- --------------------------------------------------------------------------
-- M.sightlen_for(distance_wu) / M.flight_ticks(sightLen) and the shell model
-- --------------------------------------------------------------------------
local MAX_SIGHTLEN = 14   -- longest gunsight (half tiles): a shell never flies past 14*128 wu
                          -- (M.set_rules reads gunsight_max)
M.MAX_SIGHTLEN = MAX_SIGHTLEN

-- The old model (C.LGM_SHELL_MODEL_RULES false for the kill-LGM aim,
-- C.SHELL_MODEL_RULES_ALL false for the other sites): a shell bursts 128 wu
-- a sight step out, 4*sl - 5 ticks after it leaves.
function M.sightlen_for(distance_wu)
  local s = math.floor(distance_wu / 128 + 0.5)
  if s < 2  then return 2  end
  if s > MAX_SIGHTLEN then return MAX_SIGHTLEN end
  return s
end

-- C.LGM_SHELL_MODEL_RULES (2026-11-21): where and when a tank shell ends,
-- from the game rules, for the kill-LGM and capture-LGM-hunt aim.
-- Engine facts (tank.c 683-689, shells.c shellsAddItem / shellLifeTicks /
-- shellsUpdate, server_sim_tick.c):
--   * the tank fires with len = sight / 2; the shell starts shell_start_add
--     steps of shell_speed ahead of the tank;
--   * its life is L = max(0, 1 + floor(shell_life * sight / 2) -
--     shell_start_add) moves of shell_speed; tankUpdate runs before
--     shellsUpdate, so the first move is on the fire tick;
--   * on the update after the last move it bursts where it stands, L ticks
--     after the fire tick;
--   * so it bursts shell_speed * (shell_start_add + L) wu out: classic
--     128 * sight + 32, not 128 * sight (play test 20261121_231141: all 13
--     full-life hunt shells burst 31-39 wu past the brain's burst);
--   * a bot's shell is tested against a builder one tick before the burst
--     (shells.c SHELL_LGM_REWIND_LESS), so the man that counts is where he
--     is L - 1 ticks after the fire tick: classic 4 * sight - 5, the old
--     flight time.
-- The rules come from info.rules (M.set_rules, once a think in perception),
-- with the classic table (sim_rules.c simRulesClassic) when a host sends
-- none. No new numbers: the classic values only stand in for a missing rule.
-- ret_tol: lgm_return_tolerance (C.LGM_AIM_RETURN_PURSUIT), the box half-size
-- in which a man walking home enters his tank (lgm.c lgmReturn); classic
-- LGM_RETURN_MAX_GOAL (lgm.h, 16 * 8 = 128 wu). arrive: lgm_arrive_tolerance,
-- the box half-size of his arrival at a destination (lgm.h LGM_MAX_GOAL 16).
local SR = { speed = 32, life = 8, start_add = 5, sight_max = 14, build = 20, ret_tol = 128,
             arrive = 16 }
M.SHELL_RULES = SR

local function rule_num(r, k, dflt, lo)
  local v = r and r[k]
  if type(v) == "number" and v >= lo then return v end
  return dflt
end

function M.set_rules(rules)
  SR.speed     = rule_num(rules, "shell_speed", 32, 1)
  SR.life      = rule_num(rules, "shell_life", 8, 1)
  SR.start_add = rule_num(rules, "shell_start_add", 5, 0)
  SR.sight_max = math.floor(rule_num(rules, "gunsight_max", 14, 2))
  SR.build     = rule_num(rules, "lgm_build_ticks", 20, 0)
  SR.ret_tol   = rule_num(rules, "lgm_return_tolerance", 128, 1)
  SR.arrive    = rule_num(rules, "lgm_arrive_tolerance", 16, 1)
  -- The module's own copies of the arrival box and the longest sight.
  LGM_ARRIVE_WU = SR.arrive
  MAX_SIGHTLEN = SR.sight_max
  M.MAX_SIGHTLEN = MAX_SIGHTLEN
end

local function life_moves(sl)
  local L = 1 + math.floor(SR.life * sl / 2) - SR.start_add
  if L < 0 then return 0 end
  return L
end

-- Which model a call uses. The functions below take an optional last
-- argument `on`: nil = C.LGM_SHELL_MODEL_RULES (the kill-LGM and
-- capture-LGM-hunt aim); the other sites pass M.all_on().
local function model_on(on)
  if on == nil then return C.LGM_SHELL_MODEL_RULES end
  return on
end

-- C.SHELL_MODEL_RULES_ALL (2026-11-22): the same rules model for every
-- other site that needs where a tank shell ends: the mine shots
-- (steering.lua demine_steer and the sea-pill detonate), the pill and tank
-- fire ranges (steering.lua, attack.lua), danger.lua's own-shell start, and
-- the debug crosshairs. false = 128 * sight wu, as before.
function M.all_on()
  return C.SHELL_MODEL_RULES_ALL and true or false
end

-- C.DRIVEBY_YIELD_LGM_KILL (2026-11-22): does the kill-LGM fire check
-- (init.lua) have a hostile builder in range this think? The same gates as
-- that check before its aim test: not in a boat, shells above
-- SHELL_RESERVE, the man not spared by peace, and Euclidean distance within
-- KILL_LGM_SHOOT_RANGE squares. Only builders this player sees
-- (state.perc.enemy_lgms). While true, the drive-by tank shots hold fire, so
-- the shell and the reload stay for the man.
function M.man_in_fire_range(state, info)
  if info.inboat or (info.shells or 0) <= C.SHELL_RESERVE then return false end
  local lgms = state.perc and state.perc.enemy_lgms
  if not lgms then return false end
  local r = C.KILL_LGM_SHOOT_RANGE * 256
  local r2 = r * r
  local spared = require("attack").peace_spared
  for _, elm in ipairs(lgms) do
    local dx, dy = (elm.wx or 0) - info.tankx, (elm.wy or 0) - info.tanky
    if dx * dx + dy * dy <= r2 and not spared(state, elm.idnum) then return true end
  end
  return false
end

-- The longest sight the aim may use.
function M.max_sight(on)
  if model_on(on) then return SR.sight_max end
  return MAX_SIGHTLEN
end

-- How far out (wu, along the nose) a shell fired at sight sl bursts.
function M.shell_travel(sl, on)
  if model_on(on) then return SR.speed * (SR.start_add + life_moves(sl)) end
  return 128 * sl
end

-- The kill-LGM fire check's line of sight (init.lua, before a shot).
-- C.LGM_FIRE_LOS_STRICT (2026-11-21, play test 20261121_231141_1, bot 2,
-- tick 4888): the old walk stopped at the man's tile BEFORE the blocker
-- test, and the answer was kept for KILL_LGM_LOS_CHECK_INTERVAL ticks. The
-- man built pill #2 on his work tile (140,115) at tick 4856 and stood on it
-- to 4883; the check at about 4880 said "clear", and the shell at 4888,
-- aimed at him one tile on, hit the pill. With the knob on, the walk runs
-- to the AIM tile (the burst), tests the man's tile like any other, and the
-- answer is kept only while the man's tile and the aim tile stay the same.
--
-- los_cache_ok(ce, now, interval, man_mx, man_my, aim_mx, aim_my): may
-- the kept answer ce be used?
function M.los_cache_ok(ce, now, interval, man_mx, man_my, aim_mx, aim_my)
  if not ce or (now - ce.tick) >= interval then return false end
  if not C.LGM_FIRE_LOS_STRICT then return true end
  return ce.mmx == man_mx and ce.mmy == man_my
         and ce.amx == aim_mx and ce.amy == aim_my
end

-- fire_line_blocked(tiles, q, stops): is the shot blocked? tiles = the
-- tiles the shell crosses (cpf.simulate_shot), in order. q = { tank_wx,
-- tank_wy, aim_wx, aim_wy, origin_mx, origin_my, man_mx, man_my, aim_mx,
-- aim_my, dest_mx, dest_my (LGM_DEST_AIM: the destination pill's tile is
-- the target, not a blocker; nil when not aimed at it) }. stops(mx, my) is
-- true for a tile that stops the shell (a wall, a live pill, a base under
-- the engine rule). The tank's own tile is never tested.
function M.fire_line_blocked(tiles, q, stops)
  local strict = C.LGM_FIRE_LOS_STRICT
  -- Knob on: no tile whose centre is more than half a tile past the aim
  -- point is on the shell's path.
  local far2
  if strict then
    local adx, ady = q.aim_wx - q.tank_wx, q.aim_wy - q.tank_wy
    local far = math.sqrt(adx * adx + ady * ady) + 128
    far2 = far * far
  end
  for ti = 1, #tiles do
    local t = tiles[ti]
    if strict then
      -- The aim tile is where the shell bursts: a live pill or a wall there
      -- stops it at that tile, and the blast on a solid tile kills the man
      -- on it, which is where the aim puts him. The man's tile, when the
      -- aim is elsewhere, is tested like any other tile below.
      if t.mx == q.aim_mx and t.my == q.aim_my then return false end
      local cdx = t.mx * 256 + 128 - q.tank_wx
      local cdy = t.my * 256 + 128 - q.tank_wy
      if cdx * cdx + cdy * cdy > far2 then return false end
    elseif t.mx == q.man_mx and t.my == q.man_my then return false end
    if q.dest_mx and t.mx == q.dest_mx and t.my == q.dest_my then return false end
    if not (t.mx == q.origin_mx and t.my == q.origin_my) and stops(t.mx, t.my) then
      return true
    end
  end
  return false
end

-- The farthest a shell flies (the reach of the longest sight).
function M.max_travel(on)
  return M.shell_travel(M.max_sight(on), on)
end

-- How far out the shell is t ticks after it leaves, on the flight_ticks
-- clock (it is at shell_travel(sl) when t = flight_ticks(sl)).
function M.shell_dist_at(t, on)
  if model_on(on) then return SR.speed * (SR.start_add + 1 + t) end
  return 32 * (t + 5)
end

-- The sight whose burst is nearest distance_wu, for the kill-LGM and
-- capture-LGM-hunt aim (the old sightlen_for with the knob off). `on`: see
-- model_on.
function M.sight_for(distance_wu, on)
  if not model_on(on) then return M.sightlen_for(distance_wu) end
  local best, best_e = 2, math.huge
  for sl = 2, SR.sight_max do
    local e = math.abs(M.shell_travel(sl, true) - distance_wu)
    if e < best_e then best, best_e = sl, e end
  end
  return best
end

function M.flight_ticks(sightLen, on)
  if model_on(on) then
    -- The burst is L ticks after the fire tick; the builder test is one
    -- tick before it (see above).
    local t = life_moves(sightLen) - 1
    if t < 1 then return 1 end
    return t
  end
  -- shells.c:133 (post-PR-77 formula):
  --   shellLifeTicks(len) = 1 + SHELL_LIFE(8)*len - SHELL_START_ADD(5)
  -- Tank passes len = sightLen/2 (tank.c:683-689), and the builder test is
  -- one tick before the burst, so:
  --   ticks-to-impact = 1 + 8*(sightLen/2) - 5 - 1 = 4*sightLen - 5
  -- The +1 was restored in PR #77 to match the WinBolo v1 formula
  -- (commit 63888991 had dropped it as a trajectory-dot display fix
  -- but that shortened all shell lifetimes by one tick).
  local t = 4 * sightLen - 5
  if t < 1 then return 1 end
  return t
end

-- --------------------------------------------------------------------------
-- M.predict_aim(tank_wx, tank_wy, lgm, h)   -- h = per-LGM history entry
--   → aim_wx, aim_wy, sightLen, flight_ticks, distance_wu, tier
--
-- Two-tier predictor:
--   dest_lock: 3-window straight-line match locked a map-edge dest;
--              sim_forward_to_dest produces engine-faithful motion
--              (terrain-aware v_max, wall sliding, corner blocks).
--   linear:    fallback when no 3-match yet — pos + v*T, two-pass refit.
-- Both use the same two-pass arrival-time refit on the OUTPUT to pick
-- the final sightLen.
-- --------------------------------------------------------------------------
-- Lead scale on the extrapolation: C.KILL_LGM_LEAD_SCALE, read at each
-- call so a cfg= override works.  It scales both tiers (the linear
-- v*T step and the number of engine-sim steps on the dest_lock path).
-- T (flight_ticks) and the man's velocity are now both in brain ticks,
-- so the textbook lead is right and the scale is 1.00.  The old 0.77
-- came from a time when the two clocks did not match; with today's
-- units it under-led by exactly 23% (flight 43 brain ticks, man walks
-- 16 wu per brain tick) and the shell landed behind the man.
-- KEEL value 0.77 lives in PRESETS.keel.
function M.lead_scale()
  return C.KILL_LGM_LEAD_SCALE
end

-- --------------------------------------------------------------------------
-- LGM_DEST_HOLD_FIRE: fire at a locked destination pill only when the shell
-- goes off while the man stands on the pill tile.
--
-- Engine facts the timeline uses:
--   * shell position after t flight ticks = tank + shell_dist_at(t) wu
--     along the line (the same clock flight_ticks uses: it reaches
--     shell_travel(sl) at t = flight_ticks(sl); with C.LGM_SHELL_MODEL_RULES
--     off, 32*(t+5) wu and 128*sl wu at 4*sl - 5).
--   * a LIVE pill (armour > 0) stops the shell on the first tick it is inside
--     the pill tile and the blast goes off at the tile centre
--     (shellsCalcCollision -> pillsIsPillHit, shells.c:722-730).
--   * a DEAD pill does not (pillsIsPillHit needs armour > 0,
--     pillbox.c:652): the shell flies on and ends its life at
--     shell_travel(sl).  The
--     repair on his arrival makes it live at once, so a shell that is inside
--     the tile at or after his arrival tick goes off then.
--   * a LIVE pill's tile is solid for the builder death test: the blast kills
--     him only if he is ON the pill tile.  A DEAD pill's tile is open ground
--     (lgm.c lgmBlastCatches tests pillsIsPillHit, armour > 0): the shell
--     that flies over and ends at shell_travel(sl) kills him only within the
--     builder blast reach of where it ends (128 wu here; the lgm_blast_shape
--     rule where U.lgm_open_blast_catches exists), on the tile or off it.  C.BLAST_DEAD_PILL_OPEN false
--     (KEEL, or unset) keeps the old rule, where a dead pill's tile was
--     solid too.
--   * he stands on it for LGM_BUILD_TIME (20) game ticks after arriving:
--     the arrival tick sets waitTime = 20 (lgm.c:843), the next 20 ticks
--     only count it down (lgm.c:174-176), and the tick after that is his
--     first lgmReturn step (lgm.c:180-182).  So after arriving at step
--     s_arrive he is still at the arrival point through s_arrive + 20.
--   * then he walks home: lgmReturn heads for his tank's position every
--     tick (utilCalcAngle to tankGetWorld, lgm.c:910-916) at
--     man_speed_refuel_base (16, the same as the walk in) while he is on the
--     build tile (blessX/Y stays set after the build until he leaves it,
--     lgm.c:932-933, 967-971).  He is still ON the pill tile until he
--     crosses its edge, and the pill is live by then (repaired on arrival),
--     so a shell in the tile goes off at the centre and kills him.
--     s_exit = the walk-off steps after which he is still on the tile
--     (dest_exit_steps: steps from the centre toward his tank's last known
--     position, until his tile is no longer the pill tile, minus the step
--     that takes him off).  No known tank position: s_exit = s_arrive -
--     s_enter (the walk in, mirrored).
--   * on-tile window, both ends inclusive: [s_enter, s_arrive + 20 + s_exit].
--     Notes: the sim puts him at the centre on arrival; the engine leaves him
--     where the arrive test passed (within 16 wu), so the real walk-off can
--     be one step shorter or longer.  A tank that is dead when he is due to
--     leave keeps him waiting on the tile (lgm.c:183-185): not counted.
-- Time units: flight ticks x lead_scale() (C.KILL_LGM_LEAD_SCALE) = man sim steps, the same
-- conversion predict_aim uses for the lead.
-- --------------------------------------------------------------------------
local DWELL_STEPS      = 20  -- lgm.h LGM_BUILD_TIME; the live lgm_build_ticks is SR.build
M.DEST_DWELL_STEPS = DWELL_STEPS

-- First flight tick (>= 1) at which a shell fired from the tank at the tile
-- centre is inside tile (mx, my).  Capped at T_full.
function M.shell_tile_entry_ticks(tank_wx, tank_wy, mx, my, T_full)
  local cx, cy = mx * 256 + 128, my * 256 + 128
  local dx, dy = cx - tank_wx, cy - tank_wy
  local D = math.sqrt(dx * dx + dy * dy)
  if D < 1 then return 1 end
  local ux, uy = dx / D, dy / D
  for t = 1, T_full do
    local d = M.shell_dist_at(t)
    local x, y = tank_wx + ux * d, tank_wy + uy * d
    if bit.rshift(math.floor(x), 8) == mx and bit.rshift(math.floor(y), 8) == my then
      return t
    end
  end
  return T_full
end

-- Walk the man toward the pill centre one engine-faithful step at a time.
--   s_enter  = first step his tile is the pill tile (0 = on it now), nil if
--              not within max_steps
--   s_arrive = step he arrives (sim holds him at the centre), nil if not
--              within max_steps
--   stalled  = true when the sim stopped him before he reached the tile
--              (a wall, or another pill on the way: the brain map reads
--              T_PILLBOX there, speed 0)
function M.dest_pill_timeline(lgm_wx, lgm_wy, pill, max_steps)
  local wx, wy = lgm_wx + 0.0, lgm_wy + 0.0
  local s_enter
  if bit.rshift(math.floor(wx), 8) == pill.mx and bit.rshift(math.floor(wy), 8) == pill.my then
    s_enter = 0
  end
  if math.abs(wx - pill.cx) <= LGM_ARRIVE_WU and math.abs(wy - pill.cy) <= LGM_ARRIVE_WU then
    return s_enter or 0, 0, false
  end
  for s = 1, max_steps do
    local nx, ny = M.sim_forward_to_dest(wx, wy, pill.cx, pill.cy, 1, pill.mx, pill.my)
    if nx == wx and ny == wy then return s_enter, nil, s_enter == nil end
    wx, wy = nx, ny
    if not s_enter and bit.rshift(math.floor(wx), 8) == pill.mx
                   and bit.rshift(math.floor(wy), 8) == pill.my then
      s_enter = s
    end
    if wx == pill.cx and wy == pill.cy then return s_enter or s, s, false end
  end
  return s_enter, nil, false
end

-- The walk off the pill tile after the build.  Steps the man from the pill
-- centre toward (home_wx, home_wy) with the same engine-faithful stepper as
-- the walk in (pill tile blessed: MAN_SPEED_BLESSED on it, like lgmReturn's
-- man_speed_refuel_base).  Returns
--   s_exit  = the steps after which he is still on the pill tile (the step
--             that takes him off it is not counted)
--   stalled = true when the sim stopped him on the tile (wall on the way,
--             or EXIT_CAP steps without leaving): s_exit is what he reached
local EXIT_CAP = 64   -- loop guard only: a half tile at 16 wu/step is <= 12
function M.dest_exit_steps(pill, home_wx, home_wy)
  local wx, wy = pill.cx + 0.0, pill.cy + 0.0
  for k = 1, EXIT_CAP do
    local nx, ny = M.sim_forward_to_dest(wx, wy, home_wx, home_wy, 1, pill.mx, pill.my)
    if nx == wx and ny == wy then return k - 1, true end
    wx, wy = nx, ny
    if bit.rshift(math.floor(wx), 8) ~= pill.mx or bit.rshift(math.floor(wy), 8) ~= pill.my then
      return k - 1, false
    end
  end
  return EXIT_CAP, true
end

-- Per tick, from perception: keep his tank's last known position on h for
-- the walk-off (the man walks to his tank, lgm.c:910-916).  His tank = the
-- enemy tank perception tied him to on first sighting (near_tank_idnum).
--   h.owner_src = "tank"      his tank is visible this tick
--               = "tank_last" not visible: the position we last saw it at
--   h.owner_wx/wy stay nil until his tank has been seen once.
-- C.LGM_AIM_RETURN_PURSUIT (2026-12-07): also h.owner_vx/vy, his tank's
-- velocity in wu per brain tick while it is visible: perception's measured
-- tank velocity (enemy_tanks[].vx/vy), else the step from the position seen
-- last tick (now - 1), else 0. nil while the tank is not visible.
-- C.LGM_PURSUIT_ENTER_MOVING_TICKS (2026-12-07, Andrew): also h.owner_moving,
-- the brain ticks in a row his tank was seen with a measured speed of at
-- least OWNER_MOVING_WU wu per brain tick (seen on the tick before, too).
-- 0 when it is slower, not seen, or seen after a gap.
-- h.owner_still (review 2026-12-07): the same count for ticks in a row it
-- was seen with a measured speed below OWNER_MOVING_WU (a parked tank).
local OWNER_MOVING_WU = 1  -- wu per brain tick: "moving" (no tank threshold existed)
M.OWNER_MOVING_WU = OWNER_MOVING_WU
-- C.LGM_AIM_PURSUIT_TURN_BLEND (2026-12-08): his tank's heading change, in
-- brads per brain tick, over the last OWNER_TURN_WINDOW brain ticks it was
-- seen. The engine gives a tank object its sprite frame as direction
-- (players.c playersGetBrainTanksInRect: item.frame = utilGetDir(angle),
-- 0-15, +16 on a boat), so the heading is (frame % 16) * 16 brads and a
-- turn shows as a 16-brad step. Each step is wrapped to -128..127, so 15 ->
-- 0 is one step of 16, not 240. The rate = the sum of |step| over the
-- window / the ticks the window covers. A gap in sighting starts it over.
local OWNER_TURN_WINDOW = 8  -- brain ticks
M.OWNER_TURN_WINDOW = OWNER_TURN_WINDOW
function M.tank_heading_brads(t)
  local f = t.dir
  if f == nil and t.obj then f = t.obj.direction end
  if f == nil or f < 0 or f >= 32 then return nil end  -- 255 = destroyed
  return (f % 16) * 16
end
function M.wrap_brads(d)
  return ((d + 128) % 256) - 128
end
-- Add this tick's heading to h.owner_turn_hist ({tick, brads} oldest
-- first) and set h.owner_turn_rate (brads per brain tick; 0 with fewer than
-- two samples). seen_last = the tank was seen on the tick before.
local function note_owner_turn(h, t, now, seen_last)
  local b = M.tank_heading_brads(t)
  local hist = h.owner_turn_hist
  if not (seen_last and hist) or b == nil or now == nil then
    hist = {}
    h.owner_turn_hist = hist
  end
  if b == nil or now == nil then h.owner_turn_rate = 0; return end
  hist[#hist + 1] = { now, b }
  while #hist > 1 and now - hist[1][1] > OWNER_TURN_WINDOW do
    table.remove(hist, 1)
  end
  local n = #hist
  if n < 2 then h.owner_turn_rate = 0; return end
  local sum = 0
  for i = 2, n do sum = sum + math.abs(M.wrap_brads(hist[i][2] - hist[i - 1][2])) end
  h.owner_turn_rate = sum / (hist[n][1] - hist[1][1])
end
function M.note_owner_pos(h, lgm, tanks, now)
  if not h then return end
  local id = lgm and lgm.near_tank_idnum
  if id ~= nil and h.owner_id ~= id then
    h.owner_id, h.owner_wx, h.owner_wy, h.owner_src = id, nil, nil, nil
    h.owner_tick, h.owner_moving, h.owner_still = nil, 0, 0
    if C.LGM_AIM_PURSUIT_TURN_BLEND then h.owner_turn_hist, h.owner_turn_rate = nil, 0 end
  end
  if id ~= nil and tanks then
    for _, t in ipairs(tanks) do
      if t.id == id and t.wx and t.wy then
        local seen_last = now and h.owner_src == "tank" and h.owner_tick == now - 1
        local vx, vy = t.vx, t.vy
        if vx == nil or vy == nil then
          if seen_last and h.owner_wx then
            vx, vy = t.wx - h.owner_wx, t.wy - h.owner_wy
          else
            vx, vy = 0, 0
          end
        end
        if vx * vx + vy * vy >= OWNER_MOVING_WU * OWNER_MOVING_WU then
          h.owner_moving = (seen_last and (h.owner_moving or 0) or 0) + 1
          h.owner_still = 0
        else
          h.owner_moving = 0
          h.owner_still = (seen_last and (h.owner_still or 0) or 0) + 1
        end
        if C.LGM_AIM_PURSUIT_TURN_BLEND then note_owner_turn(h, t, now, seen_last) end
        h.owner_wx, h.owner_wy, h.owner_src = t.wx, t.wy, "tank"
        h.owner_vx, h.owner_vy, h.owner_tick = vx, vy, now
        return
      end
    end
  end
  h.owner_vx, h.owner_vy, h.owner_moving, h.owner_still = nil, nil, 0, 0
  if C.LGM_AIM_PURSUIT_TURN_BLEND then h.owner_turn_hist, h.owner_turn_rate = nil, 0 end
  if h.owner_wx then h.owner_src = "tank_last" end
end

-- Per enemy LGM object, from perception: which enemy tank is his (the
-- near_tank_idnum on his entry). prev_id = the id kept from last tick's
-- match (nil on first sighting).
-- C.LGM_OWNER_BY_IDNUM (2026-12-07, Andrew): the engine gives an LGM object
-- the idnum of its owner's player number, the same idnum his tank object
-- carries (players.c playersGetBrainLgmsInRect and
-- playersGetBrainTanksInRect both call brainDataAddObject with the player
-- index `count`; perception's enemy_tanks[].id = that idnum). So his tank
-- is the enemy tank with id == ob.idnum, seen now or not.
-- Off: prev_id, else the nearest enemy tank within 4 tiles (U.rdist, wu)
-- on first sighting, else nil.
function M.owner_tank_id(ob, prev_id, enemy_tanks)
  if C.LGM_OWNER_BY_IDNUM and ob.idnum ~= nil then return ob.idnum end
  if prev_id ~= nil then return prev_id end
  local id
  local best_t_d = 4 * 256  -- 4 tile tolerance
  for _, et in ipairs(enemy_tanks) do
    local md = U.rdist(et.wx, et.wy, ob.x, ob.y)   -- world units
    if md < best_t_d then best_t_d = md; id = et.id end
  end
  return id
end

-- predict_aim's LGM_DEST_HOLD_FIRE branch.  Aims at the pill centre (the gun
-- is ready when the timing comes right) and says whether that shot kills:
--   tier "dest_pill"      -> the blast goes off while he is on the tile: fire
--   tier "dest_pill_hold" -> it does not ("early": he is not on the tile yet;
--                            "late": he has built and walked off it): hold
--                            the trigger
-- Writes the whole timeline to h.dest_timing (overlay, logs).  Returns nil
-- when the sim cannot walk him to the tile (stalled): predict_aim then uses
-- the old predictor with no hold.
function M.predict_dest_hold(tank_wx, tank_wy, lgm, h, pill)
  local dx, dy = tank_wx - pill.cx, tank_wy - pill.cy
  local D = math.sqrt(dx * dx + dy * dy)
  local sl = M.sight_for(D)
  local T_full = M.flight_ticks(sl)
  local T_entry = M.shell_tile_entry_ticks(tank_wx, tank_wy, pill.mx, pill.my, T_full)
  local LEAD = M.lead_scale()
  local s_full  = math.floor(T_full * LEAD + 0.5)
  if s_full < 1 then s_full = 1 end
  local s_entry = math.floor(T_entry * LEAD + 0.5)
  if s_entry < 1 then s_entry = 1 end
  local s_enter, s_arrive, stalled = M.dest_pill_timeline(lgm.wx, lgm.wy, pill, s_full)
  if stalled then return nil end
  -- When does the shell go off?
  local T_x, s_x, how
  -- open_blast: the shell flies over a dead pill and ends on its tile, so the
  -- blast is on open ground.  Only that case: a shell that hits the pill
  -- (a live pill, the shot that kills it included, or one he has repaired)
  -- is a hit on its tile, and only a man on the tile dies (shells.c
  -- outSquareHit, lgm.c lgmBlastCatches squareHit).
  local open_blast = false
  if pill.live then
    T_x, s_x, how = T_entry, s_entry, "live: collides entering the tile"
  elseif s_arrive and s_arrive <= s_full then
    -- Dead now, repaired (live) on his arrival: goes off at the first tick
    -- it is in the tile with the pill live.
    if s_arrive <= s_entry then
      T_x, s_x = T_entry, s_entry
    else
      s_x = s_arrive
      T_x = math.floor(s_arrive / LEAD + 0.5)
    end
    how = "dead: repaired before the shell leaves the tile"
  else
    T_x, s_x, how = T_full, s_full, "dead: flies over, ends at range"
    open_blast = C.BLAST_DEAD_PILL_OPEN and true or false
  end
  -- The walk off the tile after the build (only needed once he arrives in
  -- the look-ahead: no arrival = no "late").
  local s_exit, exit_src, exit_stalled
  if s_arrive then
    if h and h.owner_wx then
      s_exit, exit_stalled = M.dest_exit_steps(pill, h.owner_wx, h.owner_wy)
      exit_src = h.owner_src or "tank_last"
    else
      s_exit, exit_src, exit_stalled = s_arrive - (s_enter or s_arrive), "mirror", false
    end
  end
  local verdict
  local blast_wx, blast_wy, man_wx, man_wy
  if open_blast then
    -- A dead pill's tile is open ground: the shell ends shell_travel(sl)
    -- along the line to the pill centre, and he dies if the builder blast
    -- catches him there then (he has not arrived yet, so the pill is still
    -- dead). Not there = he is still on his way: hold.
    if D >= 1 then
      local travel = M.shell_travel(sl)
      blast_wx = tank_wx - dx / D * travel
      blast_wy = tank_wy - dy / D * travel
    else
      blast_wx, blast_wy = pill.cx + 0.0, pill.cy + 0.0
    end
    man_wx, man_wy = M.sim_forward_to_dest(lgm.wx + 0.0, lgm.wy + 0.0,
                                           pill.cx, pill.cy, s_x,
                                           pill.mx, pill.my)
    local bdx, bdy = man_wx - blast_wx, man_wy - blast_wy
    -- The lgm_blast_shape rule's area when this brain has the helper
    -- (U.lgm_open_blast_catches); else the engine's 128 WU circle in this
    -- tree (lgm.c lgmBlastCatches, MAP_SQUARE_MIDDLE).
    local caught
    if U.lgm_open_blast_catches then
      caught = U.lgm_open_blast_catches(bdx, bdy)
    else
      caught = bdx * bdx + bdy * bdy <= 128 * 128
    end
    if caught then
      verdict = "fire"
    else
      verdict = "early"
    end
  elseif s_enter == nil or s_x < s_enter then
    verdict = "early"
  elseif s_arrive and s_x > s_arrive + SR.build + s_exit then
    verdict = "late"
  else
    verdict = "fire"
  end
  if h then
    h.dest_timing = { verdict = verdict, how = how, live = pill.live,
                      open_blast = open_blast, blast_wx = blast_wx,
                      blast_wy = blast_wy, man_wx = man_wx, man_wy = man_wy,
                      T_full = T_full, T_entry = T_entry, T_x = T_x,
                      s_full = s_full, s_entry = s_entry, s_x = s_x,
                      s_enter = s_enter, s_arrive = s_arrive,
                      dwell = SR.build, s_exit = s_exit, exit_src = exit_src,
                      exit_stalled = exit_stalled, sl = sl, D = D }
  end
  return pill.cx + 0.0, pill.cy + 0.0, sl, T_x, D,
         (verdict == "fire") and "dest_pill" or "dest_pill_hold"
end

-- The lead point: where he is when a shell fired now lands (two-pass
-- flight-time refit).  dest_wx/dy set = the engine-faithful sim toward it
-- (bless_mx/my: the pill tile he may step onto, the sim holds him at its
-- centre -- he is never led THROUGH the pill); nil = linear v*T.
-- C.LGM_AIM_LEAD_CONVERGE: the most refits of the flight time. Not a tuning
-- value: the fixed point is reached in 2-4 steps (a man walks at most half
-- the shell speed); this only stops a loop that flips between two values.
local LEAD_CONVERGE_STEPS = 8

-- --------------------------------------------------------------------------
-- C.LGM_LEAD_STOP_RETURN (2026-11-21, Andrew): a builder who stops after a
-- walk is at work. The engine (lgm.c lgmMoveAway / lgmUpdate) gives every
-- job the same wait: the tick he arrives sets waitTime = lgm_build_ticks
-- (any job, so nothing about the job has to be seen), the next
-- lgm_build_ticks ticks only count it down, and the tick after that is his
-- first step back (lgmReturn). So a man first seen standing at tick s
-- (arrived at s - 1) stands through tick s - 1 + lgm_build_ticks.
--   left = s - 1 + lgm_build_ticks - now
--   left < 0: he is overdue (he should have taken his first step back and
--        has not: stuck, or a wait the model does not know). Andrew
--        2026-11-22: "if they don't start moving when they should, then
--        the target should jump back to its current position". The aim is
--        where he stands, whatever the flight time, until he moves.
--   flight T (x KILL_LGM_LEAD_SCALE) <= left: he is where he stands;
--   else he has walked back T - left steps, the reverse of his walk-out
--        heading, with the terrain speed the dest sim uses
--        (sim_forward_to_dest toward the map edge on that line).
-- The flight time is refitted to the lead point until it repeats (the
-- LGM_AIM_LEAD_CONVERGE loop), with that knob on or off: the plan has one
-- answer per T. The moment he moves again, update_velocity clears the stop
-- and the normal lead takes over. Returns nil when no stop is known.
function M.stop_return_plan(h, lgm)
  if not (h and h.sr_stop_tick and h.sr_ux) then return nil end
  local now = h.last_tick or h.sr_stop_tick
  local stood = now - h.sr_stop_tick
  if not stand_counts(h, stood) then return nil end
  local left = h.sr_stop_tick - 1 + SR.build - now
  local left_raw = left
  local overdue = left < 0
  if overdue then left = math.huge end      -- stop_return_at: where he stands
  local wx, wy = lgm.wx + 0.0, lgm.wy + 0.0
  local ex, ey = M.project_to_edge(wx, wy, -h.sr_ux, -h.sr_uy)
  return { wx = wx, wy = wy, left = left, left_raw = left_raw, overdue = overdue, stood = stood, ex = ex, ey = ey,
           ux = h.sr_ux, uy = h.sr_uy,
           mx = bit.rshift(math.floor(wx), 8), my = bit.rshift(math.floor(wy), 8) }
end

local function stop_return_at(sr, T)
  local t = T * C.KILL_LGM_LEAD_SCALE
  if t <= sr.left then return sr.wx, sr.wy end
  local steps = math.floor(t - sr.left + 0.5)
  if steps < 1 then return sr.wx, sr.wy end
  -- His work square is the blessed one (lgm.c blessX / blessY): he walks
  -- off it at man_speed_refuel_base even when it is now a wall or a pill.
  return M.sim_forward_to_dest(sr.wx, sr.wy, sr.ex, sr.ey, steps, sr.mx, sr.my)
end

local function stop_return_lead(tank_wx, tank_wy, sr)
  local dx, dy = tank_wx - sr.wx, tank_wy - sr.wy
  local T = M.flight_ticks(M.sight_for(math.sqrt(dx * dx + dy * dy)))
  local ax, ay = stop_return_at(sr, T)
  for _ = 1, LEAD_CONVERGE_STEPS do
    local qx, qy = tank_wx - ax, tank_wy - ay
    local nT = M.flight_ticks(M.sight_for(math.sqrt(qx * qx + qy * qy)))
    if nT == T then break end
    T = nT
    ax, ay = stop_return_at(sr, T)
  end
  return ax, ay, T
end

local function lead_point(tank_wx, tank_wy, lgm_wx, lgm_wy, vx, vy,
                          dest_wx, dest_wy, bless_mx, bless_my)
  local dx = tank_wx - lgm_wx
  local dy = tank_wy - lgm_wy
  local D  = math.sqrt(dx * dx + dy * dy)
  local T1 = M.flight_ticks(M.sight_for(D))

  local LEAD = C.KILL_LGM_LEAD_SCALE
  -- C.LGM_AIM_LEAD_CONVERGE (2026-11-21): the flight time must be the
  -- flight to the LEAD point, not to where he stands now. The old two
  -- passes below only ever lengthened it (T2 > T1). A man walking across
  -- the gun at 6 squares is 5 squares away at his lead point: T1 = 43
  -- ticks, the real flight 27, and the shell went off 230 wu ahead of him
  -- (tests/scenario/lgm_kill_lag, walk 1). So iterate T = flight(lead(T))
  -- until it repeats. Each step changes T by at most half (the man is at
  -- most half the shell's speed), so it settles in a few steps.
  if C.LGM_AIM_LEAD_CONVERGE then
    local function lead_at(T)
      if dest_wx then
        local sT = math.floor(T * LEAD + 0.5)
        if sT < 1 then return lgm_wx, lgm_wy end
        return M.sim_forward_to_dest(lgm_wx, lgm_wy, dest_wx, dest_wy, sT,
                                     bless_mx, bless_my)
      end
      return lgm_wx + vx * T * LEAD, lgm_wy + vy * T * LEAD
    end
    local T = T1
    local ax, ay = lead_at(T)
    for _ = 1, LEAD_CONVERGE_STEPS do
      local qx, qy = tank_wx - ax, tank_wy - ay
      local nT = M.flight_ticks(M.sight_for(math.sqrt(qx * qx + qy * qy)))
      if nT == T then break end
      T = nT
      ax, ay = lead_at(T)
    end
    return ax, ay
  end
  local pos1_wx, pos1_wy
  if dest_wx then
    -- Apply the lead scale by reducing the number of engine-sim
    -- iterations rather than scaling the final position — keeps the
    -- trajectory shape (wall-slides, terrain transitions) intact, just
    -- predicts fewer ticks ahead.
    local sT1 = math.floor(T1 * LEAD + 0.5)
    if sT1 < 1 then sT1 = 1 end
    pos1_wx, pos1_wy = M.sim_forward_to_dest(lgm_wx, lgm_wy, dest_wx, dest_wy, sT1,
                                             bless_mx, bless_my)
  else
    pos1_wx = lgm_wx + vx * T1 * LEAD
    pos1_wy = lgm_wy + vy * T1 * LEAD
  end

  local pdx = tank_wx - pos1_wx
  local pdy = tank_wy - pos1_wy
  local pD  = math.sqrt(pdx * pdx + pdy * pdy)
  local T2  = M.flight_ticks(M.sight_for(pD))
  local aim_wx, aim_wy = pos1_wx, pos1_wy
  if T2 > T1 then
    local extra = T2 - T1
    if dest_wx then
      local sExtra = math.floor(extra * LEAD + 0.5)
      if sExtra >= 1 then
        aim_wx, aim_wy = M.sim_forward_to_dest(pos1_wx, pos1_wy, dest_wx, dest_wy, sExtra,
                                               bless_mx, bless_my)
      end
    else
      aim_wx = pos1_wx + vx * extra * LEAD
      aim_wy = pos1_wy + vy * extra * LEAD
    end
  end
  return aim_wx, aim_wy
end

-- --------------------------------------------------------------------------
-- LGM_DEST_INTERCEPT: before the pill-tile window, try to kill him on his
-- walk in.  The lead point comes from the same sim the dest_pill_lead tier
-- uses (it walks him to the pill centre and holds him there, so the lead
-- never goes through the pill).  The walk-in shot is taken when all hold:
--   * the lead point is NOT on the pill tile: the shell meets him before he
--     steps onto it (on the tile only a blast in the tile kills him, and that
--     is the hold-fire window's job);
--   * the lead point is in reach: at most max_travel() wu from the tank
--     (a shell never flies further; MAX_SIGHTLEN * 128 with
--     C.LGM_SHELL_MODEL_RULES off);
--   * a LIVE pill is not on the shell's line before the lead point (it would
--     stop the shell: shellsCalcCollision -> pillsIsPillHit).  A dead pill
--     does not stop it.
-- Otherwise nil: predict_dest_hold (aim at the pill, fire in his on-tile
-- window).  Writes h.dest_intercept (logs, overlay): the lead point, its
-- range, the flight in man steps (s_hit) and the step he would step onto the
-- pill tile (s_enter, from the same sim; nil = not within s_hit + 1 steps).
-- --------------------------------------------------------------------------
function M.predict_dest_intercept(tank_wx, tank_wy, lgm, h, pill)
  local lgm_wx, lgm_wy = lgm.wx + 0.0, lgm.wy + 0.0
  local aim_wx, aim_wy = lead_point(tank_wx, tank_wy, lgm_wx, lgm_wy, 0.0, 0.0,
                                    pill.cx, pill.cy, pill.mx, pill.my)
  if bit.rshift(math.floor(aim_wx), 8) == pill.mx
     and bit.rshift(math.floor(aim_wy), 8) == pill.my then
    return nil   -- he is on the pill tile when the shell lands: the window's job
  end
  local fdx, fdy = aim_wx - tank_wx, aim_wy - tank_wy
  local fD = math.sqrt(fdx * fdx + fdy * fdy)
  if fD > M.max_travel() then return nil end   -- out of reach
  local sl = M.sight_for(fD)
  local T  = M.flight_ticks(sl)
  if pill.live and fD >= 1 then
    -- The shell's positions tank + shell_dist_at(t) wu along the line (the
    -- clock shell_tile_entry_ticks uses), up to the lead point.
    local ux, uy = fdx / fD, fdy / fD
    for t = 1, T do
      local d = M.shell_dist_at(t)
      if d > fD then break end
      if bit.rshift(math.floor(tank_wx + ux * d), 8) == pill.mx
         and bit.rshift(math.floor(tank_wy + uy * d), 8) == pill.my then
        return nil   -- the live pill stops the shell first
      end
    end
  end
  local s_hit = math.floor(T * M.lead_scale() + 0.5)
  if s_hit < 1 then s_hit = 1 end
  if h then
    local s_enter = M.dest_pill_timeline(lgm_wx, lgm_wy, pill, s_hit + 1)
    h.dest_intercept = { aim_wx = aim_wx, aim_wy = aim_wy, D = fD, sl = sl, T = T,
                         s_hit = s_hit, s_enter = s_enter }
  end
  return aim_wx, aim_wy, sl, T, fD
end

function M.predict_aim(tank_wx, tank_wy, lgm, h)
  -- All math here is float-precision (Lua / always produces floats;
  -- integer operands get promoted on first float op).  No floor/round
  -- in the predictor path so partial-tile positions stay exact.
  local lgm_wx = lgm.wx + 0.0   -- explicit float promotion
  local lgm_wy = lgm.wy + 0.0
  local vx = (h and h.v_ema_x) or lgm.v_ema_x or 0.0
  local vy = (h and h.v_ema_y) or lgm.v_ema_y or 0.0
  -- C.LGM_AIM_TERRAIN_SPEED: measured heading, engine terrain speed.
  if C.LGM_AIM_TERRAIN_SPEED then vx, vy = M.terrain_speed_v(lgm_wx, lgm_wy, vx, vy) end
  local tier = "linear"
  local dest_wx, dest_wy
  -- LGM_DEST_AIM: a dead pill on his straight-line heading (find_dest_pill,
  -- run by perception) is his destination.  The sim walks him to the pill
  -- centre and holds him there; bless_mx/my lets it step onto the pill tile.
  local pill = C.LGM_DEST_AIM and h and h.dest_pill or nil
  if h and h.dest_timing then h.dest_timing = nil end
  if h and h.dest_intercept then h.dest_intercept = nil end
  if h and h.pursuit then h.pursuit = nil end
  -- LGM_DEST_HOLD_FIRE: aim at the pill, fire only for a blast while he is
  -- on its tile.  nil = the sim cannot walk him there: no pill, old aim.
  if pill and C.LGM_DEST_HOLD_FIRE then
    -- LGM_DEST_INTERCEPT first: a shell that meets him on the walk in,
    -- before the pill tile, stops the repair before it starts.
    if C.LGM_DEST_INTERCEPT then
      local i_wx, i_wy, i_sl, i_ft, i_d = M.predict_dest_intercept(tank_wx, tank_wy, lgm, h, pill)
      if i_wx then return i_wx, i_wy, i_sl, i_ft, i_d, "dest_pill_lead" end
    end
    local a_wx, a_wy, a_sl, a_ft, a_d, a_tier = M.predict_dest_hold(tank_wx, tank_wy, lgm, h, pill)
    if a_wx then return a_wx, a_wy, a_sl, a_ft, a_d, a_tier end
    pill = nil
  end
  -- C.LGM_LEAD_STOP_RETURN: he stopped after a walk, so he is at work; lead
  -- him where he stands and then on his walk back (stop_return_plan). The
  -- dest-pill hold / intercept above keep their own on-tile timeline and
  -- come first. Writes h.stop_return (logs, overlay).
  if C.LGM_LEAD_STOP_RETURN then
    local sr = M.stop_return_plan(h, lgm)
    if h then h.stop_return = sr end
    if sr then
      local s_wx, s_wy, s_T = stop_return_lead(tank_wx, tank_wy, sr)
      sr.T, sr.aim_wx, sr.aim_wy = s_T, s_wx, s_wy
      local qx, qy = tank_wx - s_wx, tank_wy - s_wy
      local qD = math.sqrt(qx * qx + qy * qy)
      local qsl = M.sight_for(qD)
      return s_wx, s_wy, qsl, M.flight_ticks(qsl), qD, "stop_return"
    end
  end
  -- C.LGM_AIM_RETURN_PURSUIT: a man walking home (find_dest_pill why
  -- "returning") whose tank we see this tick: step him toward the tank's
  -- position of each tick (return_pursuit_lead). In place of the linear
  -- tier, and of a dest_lock when he is returning (review 2026-12-07: the
  -- lock is a fixed point, his tank moves); a destination pill keeps its
  -- own tier. Writes h.pursuit (fire check, lead_for_T, log).
  if C.LGM_AIM_RETURN_PURSUIT and h and not pill
     and (lgm.dest_why == "returning"
          or not (h.dest_locked and h.dest_wx and h.dest_wy)) then
    local ps = M.return_pursuit_state(lgm, h)
    if ps then
      local p_wx, p_wy = M.return_pursuit_lead(tank_wx, tank_wy, lgm_wx, lgm_wy, ps)
      h.pursuit = ps
      -- C.LGM_AIM_PURSUIT_TURN_BLEND: his tank is turning, so its measured
      -- velocity will not hold; blend the pursuit point with the
      -- straight-line point (the tier below: dest_lock or linear).
      if C.LGM_AIM_PURSUIT_TURN_BLEND and ps.turning then
        local s_dx, s_dy
        if h.dest_locked and h.dest_wx and h.dest_wy then
          s_dx, s_dy = h.dest_wx, h.dest_wy
          ps.straight_tier = "dest_lock"
        else
          ps.straight_tier = "linear"
        end
        local s_wx, s_wy = lead_point(tank_wx, tank_wy, lgm_wx, lgm_wy, vx, vy, s_dx, s_dy)
        local w = C.LGM_AIM_PURSUIT_TURN_WEIGHT
        ps.blend_w, ps.sx, ps.sy = w, s_wx, s_wy
        p_wx = w * p_wx + (1 - w) * s_wx
        p_wy = w * p_wy + (1 - w) * s_wy
      end
      local qx, qy = tank_wx - p_wx, tank_wy - p_wy
      local qD = math.sqrt(qx * qx + qy * qy)
      local qsl = M.sight_for(qD)
      return p_wx, p_wy, qsl, M.flight_ticks(qsl), qD, "return_pursuit"
    end
  end
  local bless_mx, bless_my
  if pill then
    dest_wx, dest_wy = pill.cx, pill.cy
    bless_mx, bless_my = pill.mx, pill.my
    tier = "dest_pill_lead"
  elseif h and h.dest_locked and h.dest_wx and h.dest_wy then
    dest_wx, dest_wy = h.dest_wx, h.dest_wy
    tier = "dest_lock"
  end

  -- Linear tier predicts with whatever velocity we have — even on the
  -- very first frame after a fresh sighting (perception stamps a
  -- 1-tick delta as lgm.vx/vy until update_velocity has 2+ samples,
  -- then update_velocity returns (cur − oldest_in_window) / dt over
  -- however many ticks DO exist, not waiting for the full 10-tick
  -- window).  So we always have some velocity to project with from
  -- the moment we acquire the LGM.
  local aim_wx, aim_wy = lead_point(tank_wx, tank_wy, lgm_wx, lgm_wy, vx, vy,
                                    dest_wx, dest_wy, bless_mx, bless_my)

  -- LGM_DEST_AIM: he is on the pill tile when the shell lands -> aim at the
  -- tile CENTRE.  The dead pill does not stop the shell (pillsIsPillHit needs
  -- armour > 0), so it must end its life in this tile.  With
  -- C.BLAST_DEAD_PILL_OPEN the dead pill's tile is open ground for the
  -- builder blast test (lgmBlastCatches), so the blast kills a man within
  -- 128 wu of it; without it (KEEL) the tile is solid and the blast kills a
  -- man anywhere on this tile and nobody off it.  The centre has the most
  -- margin either way.  Once he repairs it (armour > 0 on arrival) any shell entering
  -- the tile explodes at its centre anyway (shellsCalcCollision).  A LIVE
  -- damaged pill (LGM_DEST_LIVE_PILLS) stops the shell as it enters the tile,
  -- blast at the centre: the centre aim puts that blast on the tile too.
  if pill and bit.rshift(math.floor(aim_wx), 8) == pill.mx
          and bit.rshift(math.floor(aim_wy), 8) == pill.my then
    aim_wx, aim_wy = pill.cx + 0.0, pill.cy + 0.0
    tier = "dest_pill"
  end

  local fdx = tank_wx - aim_wx
  local fdy = tank_wy - aim_wy
  local fD  = math.sqrt(fdx * fdx + fdy * fdy)
  local sightLen = M.sight_for(fD)
  return aim_wx, aim_wy, sightLen, M.flight_ticks(sightLen), fD, tier
end

-- --------------------------------------------------------------------------
-- C.LGM_AIM_TERRAIN_SPEED (2026-12-07, Andrew): the man's velocity for the
-- linear lead keeps the measured heading, with the engine's speed for the
-- tile he stands on (C.MAN_SPEED, wu per brain tick; lgm.c lgmMoveAway
-- walks him at mapGetManSpeed of his square every tick). Session
-- 20261207_180326_4_oil50b_g05 bot 1, t=69290: the measured v_y read
-- 12.8 / 14.4 / 16.0 on grass, where he walks exactly 16.
--   * measured speed below C.LGM_DEST_MIN_SPEED: he is stopped or at work;
--     the measured velocity stays (0 for a man who stands).
--   * terrain speed 0 (river, a wall, a pill tile: his blessed square or a
--     boat, where the engine uses man_speed_refuel_base, which the brain
--     cannot see): the measured velocity stays.
--   * measured speed below C.LGM_AIM_TERRAIN_SPEED_MIN_FRAC x the tile's
--     speed (review 2026-12-07): he is not walking freely (slowing, turning,
--     blocked); the measured velocity stays. At or above it: the tile's speed.
-- Returns vx, vy.
-- --------------------------------------------------------------------------
function M.terrain_speed_v(wx, wy, vx, vy)
  local sp = math.sqrt(vx * vx + vy * vy)
  if sp < (C.LGM_DEST_MIN_SPEED or 3) then return vx, vy end
  local ts = man_speed_at(bit.rshift(math.floor(wx), 8), bit.rshift(math.floor(wy), 8))
  if ts <= 0 then return vx, vy end
  if sp < (C.LGM_AIM_TERRAIN_SPEED_MIN_FRAC or 0) * ts then return vx, vy end
  return vx / sp * ts, vy / sp * ts
end

-- --------------------------------------------------------------------------
-- C.LGM_AIM_RETURN_PURSUIT (2026-12-07, Andrew): a man walking home heads
-- for his tank's CURRENT position every tick (lgm.c lgmReturn:
-- tankGetWorld, utilCalcAngle, utilCalcDistance at mapGetManSpeed of his
-- square), so behind a moving tank his path bends. Step him one brain tick
-- at a time:
--   * the tank moves by its measured velocity (h.owner_vx/vy, from
--     note_owner_pos) each tick;
--   * the man moves toward that tick's tank position at man_speed_at(his
--     tile) wu; a tile of speed 0 (his blessed square, a boat) uses his
--     measured speed (ps.fb); a step into a tile of speed 0 is blocked per
--     axis, y first, as lgmReturn does;
--   * he enters the tank once both axes are within lgm_return_tolerance
--     (SR.ret_tol, 128 wu) of it, after his step (lgmReturn's arrive test).
-- No look at the enemy's state: his position and speed, his tank's
-- position and velocity, all as we see them.
-- --------------------------------------------------------------------------

-- The pursuit inputs for this tick, or nil when the tier does not apply:
-- he is "returning" (find_dest_pill, lgm.dest_why) and his tank
-- (near_tank_idnum) is visible this tick (h.owner_src == "tank").
function M.return_pursuit_state(lgm, h)
  if not (h and lgm and lgm.dest_why == "returning") then return nil end
  if h.owner_src ~= "tank" or not h.owner_wx or h.owner_id ~= lgm.near_tank_idnum then
    return nil
  end
  local mvx = h.v_ema_x or lgm.v_ema_x or 0.0
  local mvy = h.v_ema_y or lgm.v_ema_y or 0.0
  return { tx = h.owner_wx + 0.0, ty = h.owner_wy + 0.0,
           tvx = (h.owner_vx or 0) + 0.0, tvy = (h.owner_vy or 0) + 0.0,
           fb = math.sqrt(mvx * mvx + mvy * mvy), tank = h.owner_id,
           moving = h.owner_moving or 0, still = h.owner_still or 0,
           -- C.LGM_AIM_PURSUIT_TURN_BLEND: heading change above the limit.
           turn_rate = h.owner_turn_rate or 0,
           turning = C.LGM_AIM_PURSUIT_TURN_BLEND
                     and (h.owner_turn_rate or 0) > C.LGM_AIM_PURSUIT_TURN_BRADS
                     or false }
end

-- C.LGM_PURSUIT_ENTER_MOVING_TICKS (2026-12-07, Andrew): may a predicted
-- entry (the fire check's enters, from this ps or from lead_for_T) hold the
-- shot? Only when his tank has been moving for at least that many brain
-- ticks in a row (ps.moving, note_owner_pos). A tank that just set off from
-- rest has a measured velocity near 0, so the sim walks him into a tank
-- that is really driving away (try2: hold every tick, walk home 108 ticks,
-- no shot). Otherwise the entry is ignored: the shot is checked as normal,
-- at the same pursuit aim point.
-- Review 2026-12-07: also when his tank has been seen STILL (speed below
-- OWNER_MOVING_WU) for that many ticks in a row (ps.still, h.owner_still):
-- a parked tank does not drive away, so the entry is real.
function M.pursuit_entry_holds(ps)
  if not ps then return false end
  local n = C.LGM_PURSUIT_ENTER_MOVING_TICKS
  return (ps.moving or 0) >= n or (ps.still or 0) >= n
end

-- Walk him `steps` brain ticks. Returns end_wx, end_wy, enters (bool),
-- enter_k (the tick he enters; nil when he does not). On entry the end
-- point is where he stands as he enters.
function M.return_pursuit_sim(wx, wy, ps, steps)
  local tx, ty = ps.tx, ps.ty
  local tol = SR.ret_tol
  for k = 1, steps do
    tx, ty = tx + ps.tvx, ty + ps.tvy
    local cur_mx = bit.rshift(math.floor(wx), 8)
    local cur_my = bit.rshift(math.floor(wy), 8)
    local sp = man_speed_at(cur_mx, cur_my)
    if sp <= 0 then sp = ps.fb or 0 end
    local ddx, ddy = tx - wx, ty - wy
    local d = math.sqrt(ddx * ddx + ddy * ddy)
    if d >= 1 and sp > 0 then
      local nx = wx + ddx / d * sp
      local ny = wy + ddy / d * sp
      local new_mx = bit.rshift(math.floor(nx), 8)
      local new_my = bit.rshift(math.floor(ny), 8)
      if new_my == cur_my or not is_blocked(cur_mx, new_my) then
        wy = ny
      else
        new_my = cur_my
      end
      if (new_mx == cur_mx and new_my == cur_my) or not is_blocked(new_mx, new_my) then
        wx = nx
      end
    end
    if math.abs(wx - tx) <= tol and math.abs(wy - ty) <= tol then
      return wx, wy, true, k
    end
  end
  return wx, wy, false, nil
end

-- The lead point for a flight of T brain ticks (KILL_LGM_LEAD_SCALE scales
-- the steps, as the dest_lock sim does). Returns wx, wy, enters, enter_k.
function M.return_pursuit_at(wx, wy, ps, T)
  local s = math.floor(T * C.KILL_LGM_LEAD_SCALE + 0.5)
  if s < 1 then return wx, wy, false, nil end
  return M.return_pursuit_sim(wx, wy, ps, s)
end

-- predict_aim's tier: the flight time refit as lead_point does (the
-- C.LGM_AIM_LEAD_CONVERGE loop, else the old two-pass T2 > T1 refit).
-- Fills ps.T, ps.ex/ey, ps.enters, ps.enter_k. Returns aim_wx, aim_wy.
function M.return_pursuit_lead(tank_wx, tank_wy, lgm_wx, lgm_wy, ps)
  local dx, dy = tank_wx - lgm_wx, tank_wy - lgm_wy
  local T = M.flight_ticks(M.sight_for(math.sqrt(dx * dx + dy * dy)))
  local ax, ay, en, k = M.return_pursuit_at(lgm_wx, lgm_wy, ps, T)
  if C.LGM_AIM_LEAD_CONVERGE then
    for _ = 1, LEAD_CONVERGE_STEPS do
      local qx, qy = tank_wx - ax, tank_wy - ay
      local nT = M.flight_ticks(M.sight_for(math.sqrt(qx * qx + qy * qy)))
      if nT == T then break end
      T = nT
      ax, ay, en, k = M.return_pursuit_at(lgm_wx, lgm_wy, ps, T)
    end
  else
    local qx, qy = tank_wx - ax, tank_wy - ay
    local T2 = M.flight_ticks(M.sight_for(math.sqrt(qx * qx + qy * qy)))
    if T2 > T then
      T = T2
      ax, ay, en, k = M.return_pursuit_at(lgm_wx, lgm_wy, ps, T)
    end
  end
  ps.T, ps.ex, ps.ey, ps.enters, ps.enter_k = T, ax, ay, en, k
  return ax, ay
end

-- --------------------------------------------------------------------------
-- C.LGM_AIM_LEAD_AT_LAUNCH_SL (2026-12-07, Andrew): the lead point for a
-- FORCED flight time T (brain ticks), with the tier predict_aim picked.
-- The fire check calls this when the shell leaves with another sight than
-- the one the lead was made for (session 20261207_180326_4_oil50b_g05 bot 1,
-- t=69264: lead for sight 8, flight about 26 brain ticks; the shell left at
-- sight 9, flight 31; the man walked 5 more ticks and the shot missed by
-- 178 wu).
-- The same steps as lead_point / stop_return_at, with no refit of T:
--   linear          pos + v * T * KILL_LGM_LEAD_SCALE (v as predict_aim,
--                   C.LGM_AIM_TERRAIN_SPEED included)
--   dest_lock       sim_forward_to_dest toward h.dest_wx/wy
--   dest_pill_lead  sim toward the pill centre (blessed); on the pill tile
--                   = the tile centre, as predict_aim
--   stop_return     stop_return_at(h.stop_return, T)
--   return_pursuit  return_pursuit_at with h.pursuit (C.LGM_AIM_RETURN_PURSUIT);
--                   a 3rd and 4th value: enters (he is in his tank before
--                   T), enter_k
-- Returns aim_wx, aim_wy, or nil when the tier's aim does not depend on T
-- (dest_pill / dest_pill_hold aim at the pill centre) or no data is there.
-- No delay D: the server rewinds the target builder (lgm_aim.lua), so the
-- lead in predict_aim has none either.
-- --------------------------------------------------------------------------
function M.lead_for_T(lgm, h, tier, T)
  if not (lgm and lgm.wx and T) then return nil end
  local LEAD = C.KILL_LGM_LEAD_SCALE
  local wx, wy = lgm.wx + 0.0, lgm.wy + 0.0
  if tier == "linear" then
    local vx = (h and h.v_ema_x) or lgm.v_ema_x or 0.0
    local vy = (h and h.v_ema_y) or lgm.v_ema_y or 0.0
    if C.LGM_AIM_TERRAIN_SPEED then vx, vy = M.terrain_speed_v(wx, wy, vx, vy) end
    return wx + vx * T * LEAD, wy + vy * T * LEAD
  elseif tier == "dest_lock" then
    if not (h and h.dest_wx and h.dest_wy) then return nil end
    local sT = math.floor(T * LEAD + 0.5)
    if sT < 1 then return wx, wy end
    return M.sim_forward_to_dest(wx, wy, h.dest_wx, h.dest_wy, sT)
  elseif tier == "dest_pill_lead" then
    local pill = h and h.dest_pill
    if not pill then return nil end
    local sT = math.floor(T * LEAD + 0.5)
    local ax, ay = wx, wy
    if sT >= 1 then
      ax, ay = M.sim_forward_to_dest(wx, wy, pill.cx, pill.cy, sT, pill.mx, pill.my)
    end
    if bit.rshift(math.floor(ax), 8) == pill.mx and bit.rshift(math.floor(ay), 8) == pill.my then
      return pill.cx + 0.0, pill.cy + 0.0
    end
    return ax, ay
  elseif tier == "stop_return" then
    local sr = h and h.stop_return
    if not sr then return nil end
    return stop_return_at(sr, T)
  elseif tier == "return_pursuit" then
    local ps = h and h.pursuit
    if not ps then return nil end
    local ax, ay, en, ek = M.return_pursuit_at(wx, wy, ps, T)
    -- C.LGM_AIM_PURSUIT_TURN_BLEND: the same blend as predict_aim, with
    -- the straight-line tier's point for this T.
    if ps.blend_w and ps.straight_tier then
      local sx, sy = M.lead_for_T(lgm, h, ps.straight_tier, T)
      if sx then
        local w = ps.blend_w
        ax, ay = w * ax + (1 - w) * sx, w * ay + (1 - w) * sy
      end
    end
    return ax, ay, en, ek
  end
  return nil
end

-- --------------------------------------------------------------------------
-- C.LGM_FIRE_RETURN_HOLD (2026-12-07, Andrew): a man walking home
-- (find_dest_pill why = "returning") heads for a tank that moves, so his
-- path bends and the straight lead is weak. While the burst-to-lead gap
-- (impact_off) is above C.LGM_FIRE_RETURN_HOLD_WU but inside the fire check
-- (fire_wu) and smaller than the last tick's gap for the same man, hold the
-- shot: the aim is still closing. At most C.LGM_FIRE_RETURN_HOLD_MAX_TICKS
-- holds in a row, then the shot goes. A gap at or below the hold WU fires
-- at once; a man not returning is never held.
-- Called once per man per fire-check tick (it keeps the last gap on
-- h.ret_hold, so it runs on ticks that do not fire too).
-- Returns hold (bool), prev_off (nil = no gap last tick), held (holds
-- counted so far, this one not included).
-- Review 2026-12-07: only a hold that is the fire check's reported status
-- counts toward the MAX: the fire check calls M.return_hold_taken when
-- status "return_hold" wins. A tick where the hold would apply but another
-- status wins (enters_tank) leaves the count as it is; a tick where it
-- does not apply resets it.
-- --------------------------------------------------------------------------
function M.return_hold(h, why, off, now, fire_wu)
  if not h then return false, nil, 0 end
  local st = h.ret_hold
  if not st then st = { held = 0 }; h.ret_hold = st end
  local prev = (st.tick == now - 1) and st.off or nil
  if st.tick ~= now - 1 then st.held = 0 end
  local hold = why == "returning"
               and off > (C.LGM_FIRE_RETURN_HOLD_WU or 100)
               and off <= fire_wu
               and prev ~= nil and off < prev
               and st.held < (C.LGM_FIRE_RETURN_HOLD_MAX_TICKS or 3)
  if not hold then st.held = 0 end
  st.off, st.tick = off, now
  return hold, prev, st.held
end

-- The fire check reported "return_hold" this tick: count it. Returns the
-- holds in a row, this one included.
function M.return_hold_taken(h)
  local st = h and h.ret_hold
  if not st then return 0 end
  st.held = st.held + 1
  return st.held
end

-- --------------------------------------------------------------------------
-- The fire check's burst and launch-sight lead (init.lua; the code moved
-- here unchanged so it can run at two places, review 2026-12-07). The burst
-- of a shell fired now at info.gunrange (C.LGM_AIM_LAUNCH_POSE: the sight
-- and heading it will really leave with, lgm_aim.launch_impact; rate =
-- steering.turn_rate_brads, nil with that knob off). Then
-- C.LGM_AIM_LEAD_AT_LAUNCH_SL: when the launch sight is not target_sl, the
-- lead for the launch sight's flight (lead_for_T, the same tier) and the
-- aim moved by it (the aim error / miss deflections move with it). Writes
-- ev.launch_sl, ev.lead_T, ev.enters, ev.enter_k.
-- With C.LGM_AIM_LEAD_AT_LAUNCH_SL on, the fire check calls this BEFORE
-- its off_aim gate and LOS test, so both use the shifted aim; off, after
-- them, as before.
-- Returns cur_sl, explode_wx, explode_wy, aim_wx, aim_wy.
-- --------------------------------------------------------------------------
function M.launch_burst(state, info, now, keys, taps, elm, target_sl, aim_wx, aim_wy, ev, rate)
  local cur_sl = info.gunrange or 14
  -- C.LGM_SHELL_MODEL_RULES: the engine's burst (else 128 * sight).
  local shell_travel_wu = M.shell_travel(cur_sl)
  local rad = (info.gun_angle or 0) * C.TWO_PI / 256
  local explode_wx = info.tankx + math.sin(rad) * shell_travel_wu
  local explode_wy = info.tanky - math.cos(rad) * shell_travel_wu
  -- C.LGM_AIM_LAUNCH_POSE: score the burst of the shell as it will
  -- really leave: the sight and heading after the keys still in
  -- flight and this think's own sight / turn keys (lgm_aim.lua).
  -- The server does not rewind the shooter, so this is all of it.
  if C.LGM_AIM_LAUNCH_POSE then
    explode_wx, explode_wy, cur_sl = require("lgm_aim").launch_impact(
      state, info, now, keys, taps, rate)
    ev.launch_sl = cur_sl
  end
  -- C.LGM_AIM_LEAD_AT_LAUNCH_SL (2026-12-07): the lead point was made
  -- for the flight of target_sl; a shell that leaves with another
  -- sight flies another time. Lead him for the launch sight's flight
  -- (lead_for_T, the same tier) and score that point.
  ev.lead_T = elm.flight_ticks or 0
  -- C.LGM_AIM_RETURN_PURSUIT: he steps into his tank before the
  -- shell bursts (return_pursuit_sim); a launch-sight lead below
  -- replaces the answer for its own flight.
  ev.enters = elm.predict_tier == "return_pursuit" and elm.pursuit
              and elm.pursuit.enters or false
  ev.enter_k = ev.enters and elm.pursuit.enter_k or nil
  if C.LGM_AIM_LEAD_AT_LAUNCH_SL and target_sl and cur_sl ~= target_sl
     and elm.predicted_wx then
    local T = M.flight_ticks(cur_sl)
    local hist = state._enemy_lgm_history
    local nx, ny, en, ek = M.lead_for_T(elm, hist and elm.idnum and hist[elm.idnum],
                                        elm.predict_tier, T)
    if nx then
      aim_wx = aim_wx + (nx - elm.predicted_wx)
      aim_wy = aim_wy + (ny - elm.predicted_wy)
      ev.lead_T = T
      if elm.predict_tier == "return_pursuit" then
        ev.enters, ev.enter_k = en and true or false, ek
      end
    end
  end
  return cur_sl, explode_wx, explode_wy, aim_wx, aim_wy
end

-- --------------------------------------------------------------------------
-- M.gunrange_key(current_sightLen, target_sightLen) → bitmask
-- --------------------------------------------------------------------------
function M.gunrange_key(current_sightLen, target_sightLen)
  if not current_sightLen or not target_sightLen then return 0 end
  if current_sightLen < target_sightLen then return KEY_MORERANGE end
  if current_sightLen > target_sightLen then return KEY_LESSRANGE end
  return 0
end

M.SPLASH_WU = SPLASH_WU

-- --------------------------------------------------------------------------
-- M.tuning() — the ONE place that reads the LGM-kill master switch.
--
-- C.LGM_KILL_IMPROVED switches the whole 2026-09-13 package: the package fire
-- check, the 10-tile candidate track radius, the nearest-to-pill pick, the
-- sight that follows the candidate from admission, and the quarter-tile aim
-- refinement.  OFF (easy, medium, and PRESETS.keel) every value below is the
-- pre-package one, so the brain plays exactly as it did before: the shared
-- check is C.KILL_LGM_FIRE_WU, the capture shot uses
-- C.CAPTURE_LGM_HUNT_FIRE_WU (100 when it is -1), candidate admission by the
-- old along-the-ray test, min-perp ranking, a held range key from 2 steps
-- out, no aim refinement.
--
-- The individual knobs stay the VALUES; the master decides whether they are
-- read at all.  Callers take ONE table and test one field, instead of asking
-- `if C.LGM_KILL_IMPROVED` at every check.
--
-- The table is built once and cached: preset= / cfg= / level overrides are
-- applied at chunk load (init.lua, right after require("constants")), long
-- before the first think.  The one later writer is Brain.on_init (a runtime
-- preset= or cfg= from game.bot_init), and it calls M.reset_tuning() so the
-- next use rebuilds the table.  Each bot has its own lua_State, so this cache
-- is this bot's alone.
-- --------------------------------------------------------------------------
local _tuning

function M.tuning()
  -- live_physics moves the three fire distances with the blast reach, so a
  -- changed value rebuilds the table.
  if _tuning and _tuning._src_fire == C.LGM_KILL_FIRE_WU
     and _tuning._src_keel == C.KILL_LGM_FIRE_WU
     and _tuning._src_kill == C.LGM_ENGINE_KILL_WU then
    return _tuning
  end
  local on = C.LGM_KILL_IMPROVED and true or false
  -- Shared evaluator check: the package knob when on, else today's
  -- KILL_LGM_FIRE_WU (128, keel 64).
  local fire_wu
  if on then fire_wu = C.LGM_KILL_FIRE_WU or 128
  else fire_wu = C.KILL_LGM_FIRE_WU or 64 end
  -- Capture-hunt shot: its own override when set (>= 0).  Otherwise the
  -- shared check when on, and the pre-package 100 when off.
  local o = C.CAPTURE_LGM_HUNT_FIRE_WU or -1
  local cap_wu
  if o >= 0 then cap_wu = o
  elseif on then cap_wu = fire_wu
  else cap_wu = 100 end
  -- Armour-trigger hunt shot: the shared check when on; the old 64 when off
  -- (that site never read KILL_LGM_FIRE_WU).
  local armour_wu = on and fire_wu or 64
  -- Open-ground "can this heading kill him at all" test (perp distance from the
  -- shell ray to the man).  Never TIGHTER than the old 128: with the package off
  -- it is exactly 128, and with a wider fire check it opens to match, so the
  -- perp test can never refuse a shot the fire check would have taken.
  local perp_wu = 128
  if on and fire_wu > perp_wu then perp_wu = fire_wu end
  _tuning = {
    on              = on,
    fire_wu         = fire_wu,
    capture_fire_wu = cap_wu,
    armour_fire_wu  = armour_wu,
    perp_wu         = perp_wu,
    engine_kill_wu  = C.LGM_ENGINE_KILL_WU or 128,
    -- Candidate admission: with the package ON, a straight-line radius from the
    -- TANK in wu; nil means the old along-the-ray admission (see init.lua).
    track_wu        = on and ((C.CAPTURE_LGM_HUNT_TRACK_TILES or 10) * 256) or nil,
    pick_near_pill  = on and (C.CAPTURE_LGM_HUNT_PICK_NEAREST_PILL and true or false) or false,
    hold_min_steps  = on and (C.CAPTURE_SIGHT_HOLD_MIN_STEPS or 2) or 2,
    -- Aim target.  nil with the package off, which switches the whole
    -- refinement search out and leaves the old aim exactly as it was.
    aim_wu          = on and (C.LGM_KILL_AIM_WU or 64) or nil,
    -- How close the man must be before the refinement runs at all: the
    -- straight-line distance from the tank to his predicted point, in TILES.
    -- 0 means no limit.  nil with the package off, where aim_wu is nil too and
    -- the search never runs.
    aim_tiles       = on and (C.LGM_KILL_AIM_TILES or 5) or nil,
    aim_throttle    = on and (C.LGM_KILL_AIM_THROTTLE and true or false) or false,
    _src_fire = C.LGM_KILL_FIRE_WU, _src_keel = C.KILL_LGM_FIRE_WU,
    _src_kill = C.LGM_ENGINE_KILL_WU,
  }
  return _tuning
end

-- Drop the cached table, so the next M.tuning() reads the constants again.
-- Called by Brain.on_init after a runtime preset= / cfg= write.
function M.reset_tuning()
  _tuning = nil
end

-- C.KILL_LGM_LOS_BASES: does a base square between (x0,y0) and (x1,y1)
-- stop a shell our tank fires from (x0,y0)? The squares strictly between the
-- two ends (U.bresenham leaves both out), the fire gate's base rule
-- (U.base_tile_stops_tank_shell: hostile base, or any base from a boat).
function M.line_base_blocked(world, x0, y0, x1, y1)
  if not (world and world.base_at) then return false end
  return U.bresenham(x0, y0, x1, y1, function(cx, cy)
    return U.base_tile_stops_tank_shell(world, cx, cy, x0, y0) or nil
  end) == true
end

-- C.KILL_LGM_STUCK: is builder `idnum` blocked for kill_lgm at tick now?
-- state._kill_lgm_bl[idnum] = tick the block ends (haul_avoid.lua M.tick).
function M.target_blocked(state, idnum, now)
  local bl = state and state._kill_lgm_bl
  local t = bl and idnum ~= nil and bl[idnum]
  if not t then return false end
  if now >= t then bl[idnum] = nil; return false end
  return true
end

-- C.LGM_FIRE_INFLIGHT_HOLD (2026-12-16, Andrew, g45 p1 brain 54939): an
-- enemy builder inside a live hostile pill dies to a shell that lands on
-- his square, and the pill takes the hit. A second shell fired while the
-- first is still in the air only hits the pill: it gets angry and kills a
-- tank that came for dead pills beside it. Hold the shot when all four are
-- true, cheapest first:
--   1. the builder's square (mx, my) holds a live hostile pill;
--   2. a dead pill (on the map) is within C.LGM_FIRE_INFLIGHT_DEAD_PILL_RADIUS
--      squares (Euclidean) of the builder's square, or our armour is at or
--      below C.LGM_FIRE_INFLIGHT_LOW_ARMOUR;
--   3. a shell is in the air: any shell on our screen (info.objects, ours,
--      an ally's, an enemy's or a pill's), or one of ours in shot_tracker;
--   4. one of them reaches his square, with nothing on the way, before he
--      can walk off it (shell_lands_on).
-- Returns nil, or the shell's source ("seen" / "own"), the moves to its
-- landing and the dead pill's distance in squares (-1 = none near, the low
-- armour let the hold in).
-- The pill on his square stops every shell that reaches it, so a shell in
-- the air with that square on its line has not landed yet.

-- Brain ticks until the man at (wx, wy), moving (vx, vy) wu a brain tick
-- (perception's measure), steps off square (mx, my); nil = standing still.
local function man_exit_ticks(wx, wy, vx, vy, mx, my)
  vx, vy = vx or 0, vy or 0
  if (vx == 0 and vy == 0) or not wx then return nil end
  local function axis(p, v, lo)
    if v > 0 then return (lo + 256 - p) / v end
    if v < 0 then return (p - lo) / -v end
    return math.huge
  end
  local tx = axis(wx, vx, mx * 256)
  local ty = axis(wy, vy, my * 256)
  return math.max(0, math.floor(math.min(tx, ty)))
end

-- Does a shell walking from (sx, sy) by (vx, vy) a move, for `moves`
-- moves, reach square (mx, my) first? A wall, half wall, forest, boat,
-- another live pill, or a tank in its hit circle stops it. A tank whose
-- circle holds the shell already is the one that fired it: any other tank
-- would have been hit. (The engine's owner field is not read: nobody can see
-- who fired a shell.) Returns the move it enters the square, or nil.
local function shell_walk_hits(world, info, sx, sy, vx, vy, moves, mx, my)
  local R2 = (C.TANK_HIT_RADIUS_WU or 112) ^ 2
  local tanks = {}
  local function add(x, y)
    local dx, dy = sx - x, sy - y
    if dx * dx + dy * dy > R2 then tanks[#tanks + 1] = { x, y } end
  end
  if info then
    if info.tankx then add(info.tankx, info.tanky) end
    local OT = rawget(_G, "OBJECT_TANK")
    for _, ob in ipairs(info.objects or {}) do
      if OT and ob.type == OT and ob.x and ob.y then add(ob.x, ob.y) end
    end
  end
  local lmx, lmy = math.floor(sx / 256), math.floor(sy / 256)
  if lmx == mx and lmy == my then return 0 end
  for k = 1, moves do
    sx, sy = sx + vx, sy + vy
    local smx, smy = math.floor(sx / 256), math.floor(sy / 256)
    if smx == mx and smy == my then return k end
    if smx ~= lmx or smy ~= lmy then
      lmx, lmy = smx, smy
      local tt = U.ttype(smx, smy)
      if tt == C.T_BUILDING or tt == C.T_HALFBUILD or tt == C.T_FOREST or tt == C.T_BOAT then
        return nil
      end
      local lst = world.pill_at[smy * 256 + smx]
      if lst then
        for i = 1, #lst do
          local p = lst[i].pill
          if p and (p.health or 0) > 0 and not p.in_tank then return nil end
        end
      end
    end
    for i = 1, #tanks do
      local dx, dy = sx - tanks[i][1], sy - tanks[i][2]
      if dx * dx + dy * dy <= R2 then return nil end
    end
  end
  return nil
end

function M.inflight_hold(world, info, man)
  local mx, my = man and man.mx, man and man.my
  if not (world and mx and my and world.pill_at) then return nil end
  -- 1. a live hostile pill on his square.
  local here = false
  local lst = world.pill_at[my * 256 + mx]
  if lst then
    for i = 1, #lst do
      local p = lst[i].pill
      if p and (p.health or 0) > 0 and not p.in_tank and p.owner == "hostile" then
        here = true
        break
      end
    end
  end
  if not here then return nil end
  -- 2. a dead pill near his square.
  local R = C.LGM_FIRE_INFLIGHT_DEAD_PILL_RADIUS or 0
  local R2, dead_d2 = R * R, nil
  for _, p in pairs(world.pills or {}) do
    if (p.health or 0) <= 0 and not p.in_tank and p.mx and p.my then
      local dx, dy = p.mx - mx, p.my - my
      local d2 = dx * dx + dy * dy
      if d2 <= R2 and (not dead_d2 or d2 < dead_d2) then dead_d2 = d2 end
    end
  end
  if not dead_d2 then
    local low = C.LGM_FIRE_INFLIGHT_LOW_ARMOUR or 0
    if low <= 0 or not (info and info.armour) or info.armour > low then return nil end
  end
  local dead_d = dead_d2 and math.sqrt(dead_d2) or -1
  -- 3. a shell in the air (lazy require: shot_tracker requires this file).
  local ST = require("shot_tracker")
  local OS = rawget(_G, "OBJECT_SHOT") or 1
  local seen = 0
  for _, ob in ipairs(info and info.objects or {}) do
    if ob.type == OS and ob.x and ob.y then seen = seen + 1 end
  end
  local own = ST.in_flight_count()
  if seen == 0 and own == 0 then return nil end
  -- 4. a shell that lands on his square before he walks off it.
  local exit = man_exit_ticks(man.wx, man.wy, man.vx, man.vy, mx, my)
  local lead = M.lead_scale()
  local function in_time(k)
    return exit == nil or math.floor(k * lead + 0.5) <= exit
  end
  local N = C.LGM_SHELL_PREDICT_TICKS or 63
  for _, ob in ipairs(info and info.objects or {}) do
    if ob.type == OS and ob.x and ob.y then
      local life = ob.life
      local moves = (type(life) == "number" and life >= 0 and life <= N) and life or N
      local vx =  U.bsin_f(ob.angle or 0) * C.SHELL_SPEED
      local vy = -U.bcos_f(ob.angle or 0) * C.SHELL_SPEED
      local k = shell_walk_hits(world, info, ob.x + 0.0, ob.y + 0.0, vx, vy, moves, mx, my)
      if k and in_time(k) then return "seen", k, dead_d end
    end
  end
  if own > 0 then
    -- Our own shells, as shot_tracker has them: the whole flight from the
    -- tank at its float angle and the sight it was fired at.
    local cpf = require("cpathfinder")
    for _, s in ipairs(ST.shots) do
      if s.status == "in_flight" and s.tank_fx and s.tank_fy and s.angle then
        local path = cpf.simulate_shot_angle(s.tank_fx, s.tank_fy, s.angle, cpf.SHOT_TANK, s.sight or 0)
        if path then
          local o_mx, o_my = math.floor(s.tank_fx / 256), math.floor(s.tank_fy / 256)
          for _, q in ipairs(path) do
            if q.mx == mx and q.my == my then
              -- Moves left: from where the tracker has the shell now.
              local cx, cy = s.cur_fx or s.fire_fx, s.cur_fy or s.fire_fy
              local d = math.sqrt((q.mx * 256 + 128 - cx) ^ 2 + (q.my * 256 + 128 - cy) ^ 2)
              local k = math.max(0, math.floor(d / C.SHELL_SPEED))
              if in_time(k) then return "own", k, dead_d end
              break
            end
            if not (q.mx == o_mx and q.my == o_my) then
              local l2 = world.pill_at[q.my * 256 + q.mx]
              local stop = false
              if l2 then
                for i = 1, #l2 do
                  local p = l2[i].pill
                  if p and (p.health or 0) > 0 and not p.in_tank then stop = true break end
                end
              end
              if stop then break end
            end
          end
        end
      end
    end
  end
  return nil
end

return M
