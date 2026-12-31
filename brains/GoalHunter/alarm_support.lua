-- =========================================================================
-- alarm_support.lua -- C.ALARM_SUPPORT_PLACE (Andrew, 2026-12-10).
--
-- Recorded case: game g066 (debug session 20261210_051927_4_helm100d_g066),
-- bot1 near t=42897. Our pill #13 had a full defend alarm and no support
-- pill. bot1 sat at the 9-tile defend ring with 2 pills and placed nothing.
-- #13 was lost.
--
-- Trigger: a friendly pill with a defend alarm (low or full, the latest
-- eval_defend_pill_alarm pass: state._alarm_lvl) and no support (PSV2
-- support count 0: no other live pill of ours within PSV2_SUPPORT_R).
--
-- 1. Tile bonus (goals.lua score_cell term 21): a placement-scan tile within
--    ALARM_SUPPORT_RADIUS (Euclidean) of a triggered pill gets
--    ALARM_SUPPORT_TILE_BONUS_FULL (full alarm) or _LOW (low alarm). One
--    bonus per tile, the largest. The scan area does not change.
-- 2. Goal pick (goals.lua hysteresis): while the trigger holds, a
--    place_pill_strategic row whose tile has the bonus pays no type switch
--    and no commitment. ALARM_SUPPORT_SKIP_HYST_SCOPE: "defend" = only when
--    the current goal is defend_pill; "any" = any current goal.
-- 3. Background placement (builder.alarm_support_bg): the tank keeps its
--    goal. The builder alone places a carried pill on the support pick
--    (state._asp_pick, the last scan's winner with the bonus) when the pick
--    is within ALARM_SUPPORT_BG_LEASH of the tank now. The builder is never
--    sent across the map.
--
-- No C port: the C brain files have no placement scan, goal hysteresis or
-- builder code. Knob off: alarmed() returns nil and nothing changes.
-- =========================================================================
local C = require("constants")

local M = {}

local function sorted_ids(t)
  local ks = {}
  for k in pairs(t or {}) do ks[#ks + 1] = k end
  table.sort(ks, function(a, b)
    if type(a) == type(b) then return a < b end
    return type(a) == "number"
  end)
  return ks
end

-- The triggered pills, in id order: { { id, mx, my, level, bonus }, ...,
-- by_id = { [id] = entry } }. nil = knob off, no alarm pass, or none.
-- C.DEFEND_DEAD_SUPPORT (Andrew, 2026-12-14): the dead pill of a running
-- dead-pill defend goal (goal.dead_pill, still our dead pill on the map)
-- counts as a FULL alarm. Returns its id or nil.
function M.dead_defend_id(state, world)
  if not (C.DEFEND_DEAD_SUPPORT and C.DEFEND_DEAD_PILL) then return nil end
  local g = state and state.goal
  if not (g and g.kind == "defend_pill" and g.dead_pill and g.target_id) then return nil end
  local p = world and world.pills and world.pills[g.target_id]
  if not p or (p.health or 0) > 0 then return nil end
  if p.mx ~= (g.pill_mx or g.mx) or p.my ~= (g.pill_my or g.my) then return nil end
  if not require("place_strategic_v2").ours(p) then return nil end
  return g.target_id
end

function M.alarmed(state, world)
  if not C.ALARM_SUPPORT_PLACE then return nil end
  if not world or not world.pills then return nil end
  local dead_id = M.dead_defend_id(state, world)
  local lv = state and state._alarm_lvl
  if not lv and not dead_id then return nil end
  lv = lv or {}
  local PSV2 = require("place_strategic_v2")
  local ours, any = {}, false
  for _, id in ipairs(sorted_ids(world.pills)) do
    local p = world.pills[id]
    if PSV2.ours(p) then
      ours[#ours + 1] = { id = id, p = p }
      if lv[id] or id == dead_id then any = true end
    end
  end
  if not any then return nil end
  local sup = PSV2.support_counts(ours, C.PSV2_SUPPORT_R or 4.5)
  local out, by_id = {}, {}
  for _, e in ipairs(ours) do
    local level = lv[e.id]
    local dead = (e.id == dead_id)
    if dead then level = "full" end
    -- A dead-pill defend's pill stays triggered with support: every carried
    -- pill goes beside it (Andrew, 2026-12-14: "build all the pills in tank
    -- there"). g18p14 s4: a close support pill would end the trigger.
    if level and ((e.p.health or 0) > 0 or dead) and ((sup[e.id] or 0) == 0 or dead) then
      local bonus = (level == "low") and (C.ALARM_SUPPORT_TILE_BONUS_LOW or 0)
                    or (C.ALARM_SUPPORT_TILE_BONUS_FULL or 0)
      local a = { id = e.id, mx = e.p.mx, my = e.p.my, level = level, bonus = bonus,
                  dead = dead or nil }
      out[#out + 1] = a
      by_id[e.id] = a
    end
  end
  if #out == 0 then return nil end
  out.by_id = by_id
  return out
end

-- The score_cell context (fnt.asp): the triggered pills and r2. nil = off.
function M.ctx(state, world)
  local list = M.alarmed(state, world)
  if not list then return nil end
  local r = C.ALARM_SUPPORT_RADIUS or 6
  list.r2 = r * r
  return list
end

-- score_cell term: (bonus, pill id) for tile (cx, cy). The largest bonus
-- of the triggered pills within the radius; (0, nil) for none.
function M.bonus(asp, cx, cy)
  local best, bid = 0, nil
  for i = 1, #asp do
    local a = asp[i]
    local dx, dy = cx - a.mx, cy - a.my
    if dx * dx + dy * dy <= asp.r2 and a.bonus > best then best, bid = a.bonus, a.id end
  end
  return best, bid
end

-- C.ALARM_SUPPORT_ANY_TYPE: the id of a triggered pill within the radius
-- of tile (cx, cy), whatever its bonus; nil for none or knob off. The
-- placement scan skips the pill-type gates on such a tile.
function M.within(asp, cx, cy)
  if not C.ALARM_SUPPORT_ANY_TYPE or not asp then return nil end
  for i = 1, #asp do
    local a = asp[i]
    local dx, dy = cx - a.mx, cy - a.my
    if dx * dx + dy * dy <= asp.r2 then return a.id end
  end
  return nil
end

-- Goal pick: true = this place row skips the type switch and the
-- commitment. cur = the current goal; asp = M.alarmed of this replan.
function M.skip_hyst(cur, row_goal, asp)
  if not C.ALARM_SUPPORT_PLACE or not asp then return false end
  if not (row_goal and row_goal.kind == "place_pill_strategic" and row_goal._asp_id) then
    return false
  end
  if not asp.by_id[row_goal._asp_id] then return false end
  local scope = C.ALARM_SUPPORT_SKIP_HYST_SCOPE
  if scope == "any" then return true end
  if scope == "defend" then return cur ~= nil and cur.kind == "defend_pill" end
  return false
end

-- Pool desc chip for a place row picked with the bonus. t = the eval's
-- return table; returned as is.
function M.chip(t)
  local g = t and t.goal
  if g and g._asp_id and t.desc then
    t.desc = t.desc .. string.format(" | alarm_support{+%d pill#%s %s r=%g}",
      g._asp_bonus or 0, tostring(g._asp_id), tostring(g._asp_level),
      C.ALARM_SUPPORT_RADIUS or 6)
  end
  return t
end

return M
