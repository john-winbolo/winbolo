-- ally_talker.lua -- stands still and says "/info state goal=explore" every
-- 5 seconds, so GoalHunter team-mates count it as a live allied bot. Used by
-- tests/scenario/long_send_*.

local brain = {}
local n = 0

function brain.open(info) n = (info.player_number or 0) * 7 end

function brain.think(info)
  n = n + 1
  local out = { holdkeys = 0, tapkeys = 0 }
  if n % 250 == 0 or n % 250 == 100 then
    out.sendmessage, out.messagedest = "/info state goal=explore", 0
  end
  return out
end

function brain.close(info) end

return brain
