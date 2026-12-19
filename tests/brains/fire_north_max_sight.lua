-- fire_north_max_sight.lua -- probe brain: stand still, face north, raise
-- the gun sight to its longest range, fire while it has shells.
--
-- Used by tests/scenario/refit_dbl_no_blocker*.scenario.lua for the enemy
-- tank. In hvm20 g29 part 4 (bot1, brain tick 17279) an enemy tank shell in
-- flight was due to hit (115,125) on the builder's trip, so both blocker
-- builds were dropped. The arena parks this tank 7 squares south of that
-- square and gives it shells only when it should fire; the brain does the
-- rest, so the shells are real shells from a real tank.
--
-- Bolo angle convention: 0 = North, 64 = East, 128 = South, 192 = West;
-- KEY_TURNRIGHT increases the angle, KEY_TURNLEFT decreases it.

local brain = {}

local TOL = 0          -- brads: dead on north, so the shells stay on one column
local MAX_SIGHT = 14   -- half squares: GUNSIGHT_MAX

function brain.open(info)
end

function brain.think(info)
  local diff = (info.direction - 0) % 256
  if diff > 128 then diff = diff - 256 end
  if diff > TOL then
    return { holdkeys = KEY_TURNLEFT, tapkeys = 0 }
  elseif diff < -TOL then
    return { holdkeys = KEY_TURNRIGHT, tapkeys = 0 }
  end
  if (info.gunrange or 7) < MAX_SIGHT then
    return { holdkeys = 0, tapkeys = KEY_MORERANGE }
  end
  if (info.shells or 0) <= 0 then
    return { holdkeys = 0, tapkeys = 0 }
  end
  return { holdkeys = KEY_SHOOT, tapkeys = KEY_SHOOT }
end

function brain.close(info)
end

return brain
