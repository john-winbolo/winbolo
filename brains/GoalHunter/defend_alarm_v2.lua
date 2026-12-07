-- =========================================================================
-- defend_alarm_v2.lua -- C.DEFEND_ALARM_V2 (Andrew, 2026-12-06): the AIM test
-- for condition 1 of the defend_pill alarm (goals.lua M.defend_alarm_status).
--
-- With the knob on, condition 1's tank path is no longer "a hostile tank
-- within DEFEND_ALARM_ENEMY_TILES". It is:
--   * an enemy tank within DEFEND_ALARM_V2_AIM_TILES (10, Euclidean) of the
--     pill, AND its facing wedge (+-DEFEND_ALARM_V2_AIM_HALF_DEG, 11.25 deg =
--     one of the 16 direction steps) touches the circle of radius
--     DEFEND_ALARM_V2_AIM_RADIUS (4.5) round the pill;
--   * held DEFEND_ALARM_V2_AIM_HOLD_TICKS (50) ticks straight by the same
--     tank id;
--   * and it stays true DEFEND_ALARM_V2_AIM_OFF_TICKS (50) ticks after the
--     aim stops (the tank turned away, drove off or went out of view).
-- The LGM path of condition 1 is unchanged (goals.lua).
--
-- Streaks: M.tick runs once per brain tick (perception.update) and again,
-- idempotent, from every status call. Continuity is "the previous update
-- also saw this tank aiming at this pill", so a gap between updates never
-- invents an aim the brain did not see, and never needs a tick tolerance.
--
-- Tank `direction` in info.objects is the 16-step frame: 0 = north,
-- clockwise (engine atan2(dx, -dy)). Map y grows to the south.
-- =========================================================================
local C = require("constants")

local M = {}

local sqrt, atan2, asin, abs, pi = math.sqrt, math.atan2, math.asin, math.abs, math.pi
local TWO_PI = 2 * pi

-- Aim test, pure. (tx, ty) tank square, dir16 its 16-step facing, (px, py)
-- the pill square, r the circle radius, half_deg the wedge half width.
-- Returns hit, d (tiles), off_deg (angle between facing and the pill
-- centre), lim_deg (half wedge + the circle's angular half width).
function M.aim_hit(tx, ty, dir16, px, py, r, half_deg)
  local vx, vy = px - tx, py - ty
  local d = sqrt(vx * vx + vy * vy)
  if d <= r then return true, d, 0, 180 end
  local phi  = atan2(vx, -vy)
  local face = (dir16 or 0) * TWO_PI / 16
  local diff = abs((phi - face + pi) % TWO_PI - pi)
  local lim  = math.rad(half_deg) + asin(r / d)
  return diff <= lim, d, math.deg(diff), math.deg(lim)
end

-- "Our" pill for the aim test: friendly or allied, alive, on the map.
local function ours_alive(p)
  return p and (p.owner == "friendly" or p.owner == "allied")
         and (p.health or 0) > 0
         and not (p.in_tank or p.carrier or p._synth_carry)
end

-- Facing of a perception enemy-tank entry (16-step frame), or nil.
local function dir_of(et)
  if et.dir16 ~= nil then return et.dir16 end
  return et.obj and et.obj.direction
end

-- Update every (pill, enemy id) streak for tick `now`. Idempotent per tick.
-- state._dav2 = { t = last update tick, s = { [pid] = { [eid] = streak } } }
-- streak = { first, last (ticks of the current aim run), held_last (last
-- tick of a run that had reached HOLD), mx, my (tank square last seen
-- aiming) }.
function M.tick(state, world, now)
  if not C.DEFEND_ALARM_V2 then return end
  local st = state._dav2
  if not st then st = { t = nil, s = {} }; state._dav2 = st end
  if st.t == now then return end
  local prev = st.t
  st.t = now
  local R    = C.DEFEND_ALARM_V2_AIM_TILES or 10
  local R2   = R * R
  local ar   = C.DEFEND_ALARM_V2_AIM_RADIUS or 4.5
  local hd   = C.DEFEND_ALARM_V2_AIM_HALF_DEG or 11.25
  local hold = C.DEFEND_ALARM_V2_AIM_HOLD_TICKS or 50
  local off  = C.DEFEND_ALARM_V2_AIM_OFF_TICKS or 50
  local ets  = (state.perc and state.perc.enemy_tanks) or {}
  local pills = (world and world.pills) or {}
  for pid, p in pairs(pills) do
    if ours_alive(p) then
      local ps = st.s[pid]
      for i = 1, #ets do
        local et = ets[i]
        local eid = et.id
        local dir = dir_of(et)
        if eid ~= nil and dir ~= nil and et.mx and et.my then
          local dx, dy = p.mx - et.mx, p.my - et.my
          if dx * dx + dy * dy <= R2
             and M.aim_hit(et.mx, et.my, dir, p.mx, p.my, ar, hd) then
            if not ps then ps = {}; st.s[pid] = ps end
            local s = ps[eid]
            if not s then s = {}; ps[eid] = s end
            if s.last ~= nil and prev ~= nil and s.last == prev then
              s.last = now
            else
              s.first, s.last = now, now
            end
            s.mx, s.my = et.mx, et.my
            if s.last - s.first >= hold then s.held_last = now end
          end
        end
      end
    end
  end
  -- Prune: a streak with no current run and no live off-window goes; a
  -- pill no longer ours alive goes (pairs only deletes, never adds).
  for pid, ps in pairs(st.s) do
    if not ours_alive(pills[pid]) then
      st.s[pid] = nil
    else
      local any = false
      for eid, s in pairs(ps) do
        local live = s.last == now
                     or (s.held_last ~= nil and now - s.held_last <= off)
        if live then any = true else ps[eid] = nil end
      end
      if not any then st.s[pid] = nil end
    end
  end
end

-- Condition 1 (tank path) for pill pid at tick now. Returns the list of
-- enemy tanks that pass it, sorted by tank id (deterministic), each
-- { id, mx, my, held, off_age }: held = ticks of the current aim run (or
-- the run that reached HOLD), off_age = ticks since that run's last aim.
function M.passing(state, pid, now)
  local st = state._dav2
  local ps = st and st.s[pid]
  if not ps then return {} end
  local off = C.DEFEND_ALARM_V2_AIM_OFF_TICKS or 50
  local out = {}
  for eid, s in pairs(ps) do
    if s.held_last ~= nil and now - s.held_last <= off then
      out[#out + 1] = { id = eid, mx = s.mx, my = s.my,
                        held = (s.last or now) - (s.first or now),
                        off_age = now - s.held_last }
    end
  end
  table.sort(out, function(a, b) return a.id < b.id end)
  return out
end

-- The tank that represents condition 1 for pill p: the passing tank nearest
-- the pill (its last aiming square), ties to the lower id. The live
-- perception entry when it is in view this tick, else a stand-in
-- { id, mx, my, ghost = true }. Returns (entry, dist, n_passing, rec).
function M.enemy(state, p, pid, now)
  local list = M.passing(state, pid, now)
  if #list == 0 then return nil, nil, 0, nil end
  local best, bd2 = nil, nil
  for i = 1, #list do
    local e = list[i]
    local dx, dy = (e.mx or 0) - p.mx, (e.my or 0) - p.my
    local d2 = dx * dx + dy * dy
    if bd2 == nil or d2 < bd2 then best, bd2 = e, d2 end
  end
  local live = nil
  for _, et in ipairs((state.perc and state.perc.enemy_tanks) or {}) do
    if et.id == best.id then live = et; break end
  end
  local ent = live or { id = best.id, mx = best.mx, my = best.my, ghost = true }
  local dx, dy = (ent.mx or 0) - p.mx, (ent.my or 0) - p.my
  return ent, sqrt(dx * dx + dy * dy), #list, best
end

-- Cost add for a LOW alarm (condition 2 false): +NO_HIT_COST, or
-- +NO_HIT_COST_MULTI when 2+ distinct enemy tanks pass condition 1.
function M.low_add(n_passing)
  if (n_passing or 0) >= 2 then return C.DEFEND_ALARM_V2_NO_HIT_COST_MULTI or 25 end
  return C.DEFEND_ALARM_V2_NO_HIT_COST or 50
end

-- Short label for rows and logs: "LOW aim p3 41t +50", "FULL aim p3 60t",
-- "FULL lgm". a = the status evidence table.
function M.label(a)
  local lv = (a.level == "low") and "LOW" or "FULL"
  local aim = a.aim
  local s = lv
  if aim then
    s = s .. string.format(" aim p%s %dt", tostring(aim.id), aim.held or 0)
    if (aim.off_age or 0) > 0 then s = s .. string.format(" off%dt", aim.off_age) end
    if (a.aim_n or 0) >= 2 then s = s .. string.format(" x%d", a.aim_n) end
  elseif a.lgm then
    s = s .. " lgm"
  end
  if a.level == "low" and a.v2_add then s = s .. string.format(" +%d", a.v2_add) end
  return s
end

return M
