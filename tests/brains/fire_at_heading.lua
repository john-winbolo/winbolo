-- fire_at_heading.lua -- probe brain: stand still, face one heading, fire.
--
-- Used by tests/scenario/take_cover_safer_pick.scenario.lua for the enemy
-- tank. At the incident it stood near (131,121) and shelled our pill at
-- (128,125), so shells crossed the ground our bot had to drive over. This
-- brain gives the arena the same shells without any other behaviour.
--
-- Bolo angle convention: 0 = North, 64 = East, 128 = South, 192 = West;
-- KEY_TURNRIGHT increases the angle, KEY_TURNLEFT decreases it.

local brain = {}

local HEADING = 154  -- from (131,121) toward (128,125): south-south-west
local TOL = 3

function brain.open(info)
end

function brain.think(info)
  local diff = (info.direction - HEADING) % 256
  if diff > 128 then diff = diff - 256 end
  if diff > TOL then
    return { holdkeys = KEY_TURNLEFT, tapkeys = 0 }
  elseif diff < -TOL then
    return { holdkeys = KEY_TURNRIGHT, tapkeys = 0 }
  end
  return { holdkeys = KEY_SHOOT, tapkeys = KEY_SHOOT }
end

function brain.close(info)
end

return brain
