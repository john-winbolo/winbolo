-- =========================================================================
-- approach_nudge.lua -- keep the attack_pill approach (setup) point on a
-- square a tank can enter (C.APPROACH_AVOID_BLOCKED_TILE, Dec 5 2026).
--
-- The bug: 20261205_155332_1_shakedown_chew bot1, blitz soldier on hostile
-- pill #15 (119,120). blitz_commit_negotiated put the setup point at
-- (125.88,113.26), on square (125,113), where friendly pill #8 stands. The
-- setup checks test the terrain type only, and a pill is an object, not
-- terrain. The tank drove into its own pill at speed 40 from t=11473 and did
-- not move for ~290 ticks. Then STUCK_ESCAPE blocked the TARGET pill square
-- for 600 ticks and the soldier left the blitz; the commander waited in
-- blitz_wait for nothing.
--
-- The fix, each tick of the approach step:
--   * hard: the approach point's own square is blocked (a live pill of any
--     owner, a building, a half building, deep sea for a tank not in a boat,
--     a hostile base a tank cannot drive over, off the map): move it now.
--   * soft: the tank is within NEAR_TILES of the point, cannot centre on
--     it (a blocked square inside FOOT_R of it) and the approach made no
--     progress for STALL_TICKS: move it. This runs before the steering
--     stuck detector (100 ticks to STUCK_RECOVERY, 3 of them to
--     STUCK_ESCAPE). A far tank that turns or detours is not stalled at
--     the point, so it does not trigger (peer review PR #664).
-- Only a move counts toward MAX_NUDGES. A pick that finds no point is
-- retried no sooner than RETRY_TICKS later.
-- The new point keeps the role of the setup point. In order of distance
-- from the old point (0.25-tile steps, up to MAX_STEPS):
--   1. further back on the same travel line (standoff -> old point), so the
--      charge drives the same line;
--   2. round the same ring about the pill centre (same distance from the
--      pill, so the waiting point stays out of range), both ways.
-- A candidate must let a tank centre on it (no blocked square inside
-- FOOT_R), have a clear drive line to the standoff (the standoff square
-- itself is not tested), and first-choice no more threat than the old
-- square. With no candidate that passes the threat test, the nearest one
-- that passes the rest is used; with none at all the point moves to the
-- standoff itself when a tank can stand there (no run-up), else it stays.
-- An ally tank on the square is not a blocker here: it moves.
-- =========================================================================

local C      = require("constants")
local U      = require("util")
local print2 = require("print2")
local bit    = require("bitcompat")

local M = {}

local sqrt, floor, atan2 = math.sqrt, math.floor, math.atan2 or math.atan
local sin, cos = math.sin, math.cos

M.FOOT_R      = 0.45   -- tiles: how near a blocked square a tank centre can get
M.STEP        = 0.25   -- tiles between candidates
M.MAX_STEPS   = 12     -- 3 tiles each way
M.STALL_TICKS = 50     -- soft trigger: approach ticks with no progress
M.MAX_NUDGES  = 3      -- per approach entry; only moves count
M.NEAR_TILES  = 1.5    -- soft trigger: tank centre within this of the point
                       -- (Euclidean, tiles): it is trying to stand there
M.RETRY_TICKS = 50     -- after a pick finds no point, wait this long

-- Injectable for unit tests.
M.deps = {
  ttype     = function(mx, my) return U.ttype(mx, my) end,
  threat_at = function(mx, my) return require("threat").at(mx, my) end,
}

-- Why a tank cannot enter square (mx, my), or nil when it can.
function M.blocked_reason(world, info, mx, my)
  if not U.in_map(mx, my) then return "off_map" end
  local k = my * 256 + mx
  local plist = world and world.pill_at and world.pill_at[k]
  if plist then
    for i = 1, #plist do
      local e = plist[i]
      local p = e.pill
      if p and not p.in_tank and (p.health or 0) > 0 then
        return string.format("pill#%s_%s", tostring(e.id), tostring(p.owner))
      end
    end
  end
  -- basesCantDrive: a non-ally, non-neutral base with armour above capture.
  local be = world and world.base_at and world.base_at[k]
  local b = be and be.base
  if b and (b.health or 0) > (C.BASE_MIN_ARMOUR_CAPTURE or 0) then
    local op = b.owner_player
    local self_pn = info and info.player_number
    local allies = (info and info.allies) or 0
    if op and op ~= (rawget(_G, "NEUTRAL_PLAYER") or 0xFF) and op ~= self_pn
       and bit.band(allies, bit.lshift(1, op)) == 0 then
      return "hostile_base"
    end
  end
  local tt = M.deps.ttype(mx, my)
  if tt == C.T_BUILDING then return "building" end
  if tt == C.T_HALFBUILD then return "halfbuild" end
  if tt == C.T_DEEPSEA then
    if info and info.inboat then return nil end
    return "deepsea"
  end
  if (C.TERRAIN_COST_LAND[tt] or 0) >= 9999 then return "terrain" end
  return nil
end

-- A blocked square inside FOOT_R of float point (fx, fy), or nil. The box
-- is under one square wide, so its four corners name every square it
-- touches.
function M.foot_blocked(world, info, fx, fy)
  local r = M.FOOT_R
  local seen = {}
  for i = 0, 3 do
    local cx = (i % 2 == 0) and fx - r or fx + r
    local cy = (i < 2) and fy - r or fy + r
    local mx, my = floor(cx), floor(cy)
    local k = my * 256 + mx
    if not seen[k] then
      seen[k] = true
      local why = M.blocked_reason(world, info, mx, my)
      if why then return why, mx, my end
    end
  end
  return nil
end

-- A blocked square on the drive line (fx, fy) -> (sfx, sfy), in 0.25-tile
-- samples, or nil. The tank's box (FOOT_R) is swept along the line, except
-- in the last SWEEP_END tiles before the standoff, where only the centre
-- line is tested (a standoff may stand next to walls or pills on purpose).
-- The end square (the standoff) is not tested.
M.SWEEP_END = 1.0
function M.line_blocked(world, info, fx, fy, sfx, sfy)
  local emx, emy = floor(sfx), floor(sfy)
  local dx, dy = sfx - fx, sfy - fy
  local d = sqrt(dx * dx + dy * dy)
  local n = math.ceil(d / 0.25)
  if n < 1 then return nil end
  local r = M.FOOT_R
  local seen = {}
  local function test(mx, my)
    if mx == emx and my == emy then return nil end
    local k = my * 256 + mx
    if seen[k] then return nil end
    seen[k] = true
    return M.blocked_reason(world, info, mx, my)
  end
  for i = 0, n do
    local px, py = fx + dx * i / n, fy + dy * i / n
    local why = test(floor(px), floor(py))
    if why then return why end
    if d * (n - i) / n > M.SWEEP_END then
      for j = 0, 3 do
        local cx = (j % 2 == 0) and px - r or px + r
        local cy = (j < 2) and py - r or py + r
        why = test(floor(cx), floor(cy))
        if why then return why end
      end
    end
  end
  return nil
end

-- The nearest point that keeps the setup role (see the top). Returns
-- nfx, nfy, kind ("line" / "ring" / "line_relaxed" / "ring_relaxed" /
-- "standoff"), or nil.
function M.pick(world, info, afx, afy, sfx, sfy, pcx, pcy)
  local cands = {}
  local lx, ly = afx - sfx, afy - sfy
  local ll = sqrt(lx * lx + ly * ly)
  local ux, uy
  if ll > 0.01 then ux, uy = lx / ll, ly / ll end
  local rx, ry = afx - pcx, afy - pcy
  local r = sqrt(rx * rx + ry * ry)
  local th0 = r > 0.01 and atan2(ry, rx) or nil
  for k = 1, M.MAX_STEPS do
    local s = k * M.STEP
    if ux then cands[#cands + 1] = { afx + ux * s, afy + uy * s, "line" } end
    if th0 then
      local dth = s / r
      cands[#cands + 1] = { pcx + r * cos(th0 + dth), pcy + r * sin(th0 + dth), "ring" }
      cands[#cands + 1] = { pcx + r * cos(th0 - dth), pcy + r * sin(th0 - dth), "ring" }
    end
  end
  local th_old = M.deps.threat_at(floor(afx), floor(afy))
  local relaxed
  for i = 1, #cands do
    local c = cands[i]
    local fx, fy = c[1], c[2]
    if not M.foot_blocked(world, info, fx, fy)
       and not M.line_blocked(world, info, fx, fy, sfx, sfy) then
      if M.deps.threat_at(floor(fx), floor(fy)) <= th_old then
        return fx, fy, c[3]
      end
      if not relaxed then relaxed = c end
    end
  end
  if relaxed then return relaxed[1], relaxed[2], relaxed[3] .. "_relaxed" end
  -- Last resort: drive straight to the standoff (no run-up) when the tank
  -- can stand there.
  if not M.blocked_reason(world, info, floor(sfx), floor(sfy)) then
    return sfx, sfy, "standoff"
  end
  return nil
end

-- Called each tick of the attack_pill approach step (attack.lua), after the
-- approach point is set. Moves goal.approach_fx/fy/mx/my when the point is
-- on a blocked square (hard) or the tank cannot centre on it and the
-- approach has stalled (soft). Returns true when it moved the point.
function M.check(goal, info, world, now, pmx, pmy)
  if not C.APPROACH_AVOID_BLOCKED_TILE then return false end
  if not (goal.approach_fx or goal.approach_mx) then return false end
  if (goal._approach_nudges or 0) >= M.MAX_NUDGES then return false end
  local afx = goal.approach_fx or (goal.approach_mx + 0.5)
  local afy = goal.approach_fy or (goal.approach_my + 0.5)
  local amx, amy = floor(afx), floor(afy)
  -- A failed pick is retried no sooner than RETRY_TICKS later.
  local ft = goal._approach_nudge_fail_tick
  if ft and now - ft < M.RETRY_TICKS then return false end
  local why = M.blocked_reason(world, info, amx, amy)
  local trig = "tile"
  local bmx, bmy = amx, amy
  if not why then
    local last = goal._approach_last_progress
    if not last or now - last < M.STALL_TICKS then return false end
    -- Only a tank at the point is stalled AT it.
    if not (info and info.tankx and info.tanky) then return false end
    local tdx = info.tankx / 256 - afx
    local tdy = info.tanky / 256 - afy
    if tdx * tdx + tdy * tdy > M.NEAR_TILES * M.NEAR_TILES then return false end
    why, bmx, bmy = M.foot_blocked(world, info, afx, afy)
    if not why then return false end
    trig = "stall"
  end
  local sfx = goal.standoff_fx or (goal.standoff_mx and goal.standoff_mx + 0.5)
  local sfy = goal.standoff_fy or (goal.standoff_my and goal.standoff_my + 0.5)
  if not (sfx and sfy) then return false end
  local nfx, nfy, kind = M.pick(world, info, afx, afy, sfx, sfy, pmx + 0.5, pmy + 0.5)
  if nfx then
    goal._approach_nudges = (goal._approach_nudges or 0) + 1
    goal._approach_nudge_fail_tick = nil
  else
    goal._approach_nudge_fail_tick = now
  end
  if BRAIN_DEBUG_MODE then
    print2(string.format("APPROACH_NUDGE t=%d pill=(%d,%d) trig=%s why=%s at=(%d,%d) old=(%.2f,%.2f) new=%s kind=%s standoff=(%.2f,%.2f) n=%d",
      now, pmx, pmy, trig, tostring(why), bmx or -1, bmy or -1, afx, afy,
      nfx and string.format("(%.2f,%.2f)", nfx, nfy) or "none", tostring(kind),
      sfx, sfy, goal._approach_nudges or 0))
  end
  if not nfx then return false end
  -- fast_setup.lua compares the approach with its saved S point; keep that
  -- link when the moved point was S.
  local fs = goal._fs_appr
  if fs and fs.sfx == goal.approach_fx and fs.sfy == goal.approach_fy then
    fs.sfx, fs.sfy = nfx, nfy
  end
  goal.approach_fx, goal.approach_fy = nfx, nfy
  goal.approach_mx = U.mclamp(floor(nfx))
  goal.approach_my = U.mclamp(floor(nfy))
  -- A new point: the stall timer starts again.
  goal._approach_last_progress = now
  goal._approach_last_dist = nil
  return true
end

return M
