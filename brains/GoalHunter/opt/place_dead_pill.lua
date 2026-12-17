-- =========================================================================
-- place_dead_pill.lua -- C.PLACE_DEAD_PILL_SPOTS (Andrew, 2026-12-13;
-- hvm7 g16 bot0 t=6604): the squares by a dead pill for the strategic
-- placement scan (goals.lua score_cell and the scan passes).
--
-- Dead pill: in world.pills, health 0, not in a tank, owner neutral or
-- hostile, with a known position. A dead pill with an allied pill (owner
-- friendly / allied, on the map, not in a tank) within PLACE_DEAD_PILL_R
-- is skipped. Every square within PLACE_DEAD_PILL_R (tiles, Euclidean,
-- tile centres) of a kept dead pill is in the set, once (no stacking).
-- =========================================================================

local C = require("constants")
local U = require("util")

local M = {}

local function on_map(p)
  return not (p.in_tank or p.carrier or p._synth_carry) and p.mx ~= nil and p.my ~= nil
end

local function is_dead(p)
  return (p.health or -1) == 0 and on_map(p)
         and (p.owner == "neutral" or p.owner == "hostile")
end

local function is_ally(p)
  return (p.owner == "friendly" or p.owner == "allied") and on_map(p)
end

-- The per-scan context, or nil (knob off, no world, no kept dead pill).
--   set[key]  = true for each square (key = my * 256 + mx)
--   list      = the square keys, in a fixed order (pill id, then dy, dx)
--   foci      = the kept dead pills { id, mx, my }, by id
--   skipped   = the dead pills skipped for an allied pill { id, ally }
--   done[key] = the scan has visited this square (score_cell sets it)
--   bonus     = C.PLACE_DEAD_PILL_BONUS
function M.ctx(world)
  if not C.PLACE_DEAD_PILL_SPOTS or not world or not world.pills then return nil end
  local R = C.PLACE_DEAD_PILL_R or 4
  local R2 = R * R
  local ids, allies = {}, {}
  for id, p in pairs(world.pills) do
    if is_dead(p) then ids[#ids + 1] = id
    elseif is_ally(p) then allies[#allies + 1] = p end
  end
  if #ids == 0 then return nil end
  table.sort(ids, function(a, b) return tostring(a) < tostring(b) end)
  local d = { set = {}, list = {}, foci = {}, skipped = {}, done = {},
              bonus = C.PLACE_DEAD_PILL_BONUS or 0, r = R }
  local ri = math.floor(R)
  for _, id in ipairs(ids) do
    local p = world.pills[id]
    local ally = nil
    for _, a in ipairs(allies) do
      local dx, dy = a.mx - p.mx, a.my - p.my
      if dx * dx + dy * dy <= R2 then ally = a; break end
    end
    if ally then
      d.skipped[#d.skipped + 1] = { id = id, ally = ally }
    else
      d.foci[#d.foci + 1] = { id = id, mx = p.mx, my = p.my }
      for dy = -ri, ri do
        for dx = -ri, ri do
          if dx * dx + dy * dy <= R2 then
            local cx, cy = p.mx + dx, p.my + dy
            if U.in_map(cx, cy) then
              local k = cy * 256 + cx
              if not d.set[k] then
                d.set[k] = true
                d.list[#d.list + 1] = k
              end
            end
          end
        end
      end
    end
  end
  if #d.foci == 0 then return nil end
  return d
end

-- The PSV2 / log text: "#5@(139,128) #7@(10,12)" (+ " skip=#9" per
-- skipped pill), or "none".
function M.text(d)
  if not d then return "none" end
  local t = {}
  for _, f in ipairs(d.foci) do
    t[#t + 1] = string.format("#%s@(%d,%d)", tostring(f.id), f.mx, f.my)
  end
  for _, s in ipairs(d.skipped) do t[#t + 1] = "skip=#" .. tostring(s.id) end
  return #t > 0 and table.concat(t, " ") or "none"
end

return M
