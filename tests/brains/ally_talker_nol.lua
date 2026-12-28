-- ally_talker_nol.lua -- ally_talker.lua for a bot whose builder is dead: it
-- says "/info state goal=explore nol=1" every 5 seconds. Used by
-- tests/scenario/long_send_repair_lost.

local brain = {}
local n = 0

function brain.open(info) n = (info.player_number or 0) * 7 end

function brain.think(info)
  n = n + 1
  local out = { holdkeys = 0, tapkeys = 0 }
  if n % 250 == 0 or n % 250 == 100 then
    out.sendmessage, out.messagedest = "/info state goal=explore nol=1", 0
  end
  return out
end

function brain.close(info) end

return brain
