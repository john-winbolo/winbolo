-- =========================================================================
-- standoff_terrain.lua -- C.STANDOFF_NO_WATER (Andrew, 2026-12-05).
--
-- A tank that drives onto a BOAT square picks up the boat, and a shell
-- fired from a boat explodes on the first land square (engine shells.c,
-- onBoat). DEEP SEA kills the tank. So a pill-attack standoff / engage /
-- shoot-from spot never sits on BOAT or DEEPSEA, and sits on RIVER only when
-- the target pill is nearly dead (health <= C.STANDOFF_NO_WATER_PILL_HP);
-- such a river spot stays a candidate but pays its scorer's water penalty
-- (C.STANDOFF_RIVER_LOWHP_PENALTY in attack.lua score_standoff).
--
-- Every spot picker calls water_spot_rejected(mx, my, pill) and skips the
-- spot when it returns true. With the knob off it returns false before it
-- reads anything, so the old picks are byte-identical.
-- =========================================================================
local C = require("constants")
local U = require("util")
local print2 = require("print2")

local M = {}

-- Terrain -> true: always rejected; "hp": rejected while pill hp > threshold.
local REJECT = {
  [C.T_BOAT]    = true,
  [C.T_DEEPSEA] = true,
  [C.T_RIVER]   = "hp",
}

-- Pill health used for the RIVER exception. A pill with no health field
-- counts as full health (the rule applies).
local function pill_hp(pill)
  return (pill and pill.health) or C.PILLS_MAX_HEALTH or 15
end
M.pill_hp = pill_hp   -- attack_shield.lua passes it to the C shield scan

-- Returns rejected (bool), tt (terrain read, nil when the knob is off).
function M.water_spot_rejected(mx, my, pill)
  if not C.STANDOFF_NO_WATER then return false end
  if mx == nil or my == nil then return false end
  local tt = U.ttype(mx, my)
  local r = REJECT[tt]
  if r == true then return true, tt end
  if r == "hp" then
    return pill_hp(pill) > (C.STANDOFF_NO_WATER_PILL_HP or 3), tt
  end
  return false, tt
end

-- Edge-triggered log: one STANDOFF_WATER line per new reason (source,
-- square, terrain, pill, pill health) for this bot; quiet while the same
-- reasons repeat. A scan meets several water squares in one pass, so each
-- source keeps a small set of reasons already said (cleared at 32).
function M.note(state, src, mx, my, tt, pill, pid)
  if not _G._PRINT2_ENABLED then return end
  local hp = pill and pill.health or -1
  -- No id given (pill objects carry none): name the pill by its square.
  pid = pid or (pill and pill.mx and string.format("@%d,%d", pill.mx, pill.my)) or "?"
  local key = string.format("%d|%d|%s|%s|%d", mx or -1, my or -1, tostring(tt), tostring(pid), hp)
  local st = state or M
  local all = st._standoff_water_seen
  if not all then all = {}; st._standoff_water_seen = all end
  local seen = all[src]
  if not seen then seen = { n = 0 }; all[src] = seen end
  if seen[key] then return end
  if seen.n >= 32 then seen = { n = 0 }; all[src] = seen end
  seen[key] = true
  seen.n = seen.n + 1
  print2(string.format("STANDOFF_WATER t=%d src=%s spot=(%d,%d) tt=%d pill=#%s hp=%d -> skip",
    (state and state.tick) or 0, tostring(src), mx or -1, my or -1, tt or -1, tostring(pid), hp))
end

-- Check + log in one call. Returns true when the spot must be skipped.
function M.skip(state, src, mx, my, pill, pid)
  local rej, tt = M.water_spot_rejected(mx, my, pill)
  if rej then M.note(state, src, mx, my, tt, pill, pid) end
  return rej
end

return M
