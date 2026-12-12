-- shell_nearest_tank_hold.lua -- probe brain: stand still, shell the nearest
-- tank on a fixed period, never move.
--
-- Used by tests/scenario/firefight_spot.scenario.lua for the enemy tank. In
-- hvm1211 g06 (brain ticks 14944-15041) player 0's tank stood about 6
-- squares from bot2 and hit it every 16 to 24 brain ticks. This brain gives
-- the arena that fire without any other behaviour: no driving, no dodging.
--
-- Bolo angles: 0 = North, 64 = East, 128 = South, 192 = West.
-- KEY_TURNRIGHT increases the angle, KEY_TURNLEFT decreases it.

local brain = {}

local atan2 = math.atan2 or function(y, x) return math.atan(y, x) end

local FIRE_PERIOD = 16   -- think frames between shells: a hit about every 20 brain ticks, as in g06
local TOL = 2            -- brads: fire when the gun is this close

local t = 0
local last_fire_t = -1000

-- Nearest tank other than ourselves, in world units; nil when none is in
-- view. The arena has two tanks only.
local function nearest(info)
  local bx, by, bd2 = nil, nil, math.huge
  for _, ob in ipairs(info.objects or {}) do
    if ob.type == OBJECT_TANK then
      local dx, dy = ob.x - info.tankx, ob.y - info.tanky
      local d2 = dx * dx + dy * dy
      if d2 > 64 and d2 < bd2 then bd2, bx, by = d2, ob.x, ob.y end
    end
  end
  return bx, by
end

function brain.open(info)
end

function brain.think(info)
  t = t + 1
  local wx, wy = nearest(info)
  if not wx then return { holdkeys = 0, tapkeys = 0 } end
  local want = (atan2(wx - info.tankx, -(wy - info.tanky)) * (128.0 / math.pi)) % 256
  local d = (want - info.direction) % 256
  if d > 128 then d = d - 256 end
  if d > TOL then return { holdkeys = KEY_TURNRIGHT, tapkeys = 0 } end
  if d < -TOL then return { holdkeys = KEY_TURNLEFT, tapkeys = 0 } end
  if t - last_fire_t >= FIRE_PERIOD then
    last_fire_t = t
    return { holdkeys = KEY_SHOOT, tapkeys = KEY_SHOOT }
  end
  return { holdkeys = 0, tapkeys = 0 }
end

function brain.close(info)
end

return brain
