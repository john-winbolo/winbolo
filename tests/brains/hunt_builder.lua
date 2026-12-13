-- hunt_builder.lua -- probe brain: sit still until a hostile builder is in
-- view, then drive at him and shell him. Never shoots tanks or pills.
--
-- Used by tests/scenario/fewchoices_g16_off / _on for the enemy tank that
-- killed our builder in hvm7 g16 (brain t=11515): it waits out of our tank's
-- view, and only our builder on foot brings it out.
--
-- Bolo angles: 0 = North, 64 = East, 128 = South, 192 = West.
-- KEY_TURNRIGHT increases the angle, KEY_TURNLEFT decreases it.

local brain = {}

local atan2 = math.atan2 or function(y, x) return math.atan(y, x) end

local FIRE_D = 5.0 * 256   -- world units: shoot from this close or nearer
local CHASE_D = 13 * 256   -- world units: only hunt a builder this close
local TOL = 3              -- brads: fire / drive when the gun is this close
local EVERY = 7            -- think calls between shells

local n = 0
local last_fire = -1000

-- True when the object's info has the hostile bit (OBJECT_HOSTILE).
local function hostile(ob)
  local h = OBJECT_HOSTILE or 1
  return math.floor((ob.info or 0) / h) % 2 == 1
end

-- Nearest hostile builder (on foot or under a parachute) in view.
local function target(info)
  local best, bd
  for _, ob in ipairs(info.objects or {}) do
    if (ob.type == OBJECT_BUILDMAN or ob.type == OBJECT_PARACHUTE) and hostile(ob) then
      local d = math.sqrt((ob.x - info.tankx) ^ 2 + (ob.y - info.tanky) ^ 2)
      if d <= CHASE_D and (not bd or d < bd) then best, bd = ob, d end
    end
  end
  return best, bd
end

function brain.open(info) end

function brain.think(info)
  n = n + 1
  local ob, d = target(info)
  if not ob then return { holdkeys = KEY_SLOWER, tapkeys = 0 } end
  local want = (atan2(ob.x - info.tankx, -(ob.y - info.tanky)) * (128.0 / math.pi)) % 256
  local diff = (want - info.direction) % 256
  if diff > 128 then diff = diff - 256 end
  if diff > TOL then return { holdkeys = KEY_TURNRIGHT + (d > FIRE_D and KEY_SLOWER or 0), tapkeys = 0 } end
  if diff < -TOL then return { holdkeys = KEY_TURNLEFT + (d > FIRE_D and KEY_SLOWER or 0), tapkeys = 0 } end
  if d > FIRE_D then return { holdkeys = KEY_FASTER, tapkeys = 0 } end
  if n - last_fire >= EVERY then
    last_fire = n
    return { holdkeys = KEY_SLOWER, tapkeys = KEY_SHOOT }
  end
  return { holdkeys = KEY_SLOWER, tapkeys = 0 }
end

function brain.close(info) end

return brain
