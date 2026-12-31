-- shoot_in_place.lua -- probe brain: never turn, never drive, hold fire.
--
-- Used by tests/scenario/allyfire_a_{off,on}.scenario.lua for the stand-in
-- human ally. The arena turns the tank with game.teleport(p, x, y, dir), so
-- this brain fires along whatever heading the script last set.

local brain = {}

function brain.open(info)
end

function brain.think(info)
  return { holdkeys = KEY_SHOOT, tapkeys = KEY_SHOOT }
end

function brain.close(info)
end

return brain
