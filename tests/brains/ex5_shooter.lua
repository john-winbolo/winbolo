-- ex5_shooter.lua -- probe brain for tests/scenario/ex5_firefight_build_demo
-- (also panic_drop_tank_shell). Stand still, turn to face the nearest tank that is not
-- ours, and fire one shell every EVERY think calls (1 think = 2 game ticks); 7 = 14 game ticks.
-- Bolo angle: 0 N, 64 E.
local brain = {}
local TOL, EVERY = 1, 7
local n = 0
function brain.open(info) end
function brain.think(info)
  local best, bd
  for _, ob in ipairs(info.objects or {}) do
    if ob.type == OBJECT_TANK and ob.x and ob.idnum ~= info.player_number then
      local d = (ob.x - info.tankx) ^ 2 + (ob.y - info.tanky) ^ 2
      if not bd or d < bd then best, bd = ob, d end
    end
  end
  n = n + 1
  if not best then return { holdkeys = 0, tapkeys = 0 } end
  local dx, dy = best.x - info.tankx, best.y - info.tanky
  local want = math.floor(math.atan2(dx, -dy) * 128 / math.pi + 0.5) % 256
  local diff = (info.direction - want) % 256
  if diff > 128 then diff = diff - 256 end
  if diff > TOL then return { holdkeys = KEY_TURNLEFT, tapkeys = 0 } end
  if diff < -TOL then return { holdkeys = KEY_TURNRIGHT, tapkeys = 0 } end
  if n % EVERY == 0 then return { holdkeys = 0, tapkeys = KEY_SHOOT } end
  return { holdkeys = 0, tapkeys = 0 }
end
function brain.close(info) end
return brain
