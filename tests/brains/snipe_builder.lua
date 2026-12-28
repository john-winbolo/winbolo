-- snipe_builder.lua -- probe brain: a good shot at our builder that never
-- drives. A shell bursts at the gun sight, so it picks a direction and a sight
-- whose burst lies on the builder's way, turns there, waits, and fires so that
-- he walks into the burst.
--
-- Used by tests/scenario/dossier_learn_kill_off / _on.
--
-- Bolo angles: 0 = North, 64 = East. A shell starts 160 world units
-- out and flies 32 a think: at sight s it bursts 128 s + 32 units out, 4 s - 4
-- thinks after the shot.

local brain = {}

local HIT = 80             -- world units: the burst passes this near his path
local TURN = 1.5           -- brads a think: the slowest turn it allows for
local TOL = 1              -- brads: close enough to the wanted direction
local LAG = 3              -- thinks from the key to the shell

local n, seen = 0, 0
local lx, ly, vx, vy = nil, nil, 0, 0
local plan = nil

local function hostile(ob)
  local h = OBJECT_HOSTILE or 1
  return math.floor((ob.info or 0) / h) % 2 == 1
end

local function turn(from, to)
  local diff = (to - from) % 256
  if diff > 128 then diff = diff - 256 end
  return diff
end

-- The first shot it can be ready for: { dir, sight, at = the think to fire }.
local function choose(info, ob)
  local v2 = vx * vx + vy * vy
  if v2 < 25 then return nil end
  local best
  for d = 0, 240, 16 do
    local a = d * math.pi / 128
    for s = 4, 14 do
      local px, py = info.tankx + math.sin(a) * (s * 128 + 32), info.tanky - math.cos(a) * (s * 128 + 32)
      local u = ((px - ob.x) * vx + (py - ob.y) * vy) / v2      -- thinks until he is nearest
      local mx, my = ob.x + vx * u - px, ob.y + vy * u - py
      local wait = u - (s * 4 - 4) - LAG
      if wait > math.abs(turn(info.direction, d)) / TURN + 2 * math.abs(info.gunrange - s) + 2
         and mx * mx + my * my <= HIT * HIT and (not best or wait < best.wait) then
        best = { dir = d, sight = s, wait = wait, at = n + math.floor(wait + 0.5) }
      end
    end
  end
  return best
end

function brain.open(info) end

function brain.think(info)
  n = n + 1
  local ob, bd
  for _, o in ipairs(info.objects or {}) do
    if o.type == OBJECT_BUILDMAN and hostile(o) then
      local d = (o.x - info.tankx) ^ 2 + (o.y - info.tanky) ^ 2
      if not bd or d < bd then ob, bd = o, d end
    end
  end
  if not ob then lx, plan, seen = nil, nil, 0; return { holdkeys = 0, tapkeys = 0 } end
  if lx then
    vx, vy = 0.8 * vx + 0.2 * (ob.x - lx), 0.8 * vy + 0.2 * (ob.y - ly)
  else
    vx, vy = 0, 0
  end
  lx, ly = ob.x, ob.y
  seen = seen + 1   -- his speed needs a few looks
  if not plan and seen >= 20 and n % 5 == 0 then plan = choose(info, ob) end
  if not plan then return { holdkeys = 0, tapkeys = 0 } end
  local hold, tap = 0, 0
  local diff = turn(info.direction, plan.dir)
  if diff > TOL then hold = KEY_TURNRIGHT elseif diff < -TOL then hold = KEY_TURNLEFT end
  if n % 2 == 0 then
    if info.gunrange < plan.sight then tap = KEY_MORERANGE end
    if info.gunrange > plan.sight then tap = KEY_LESSRANGE end
  end
  if n >= plan.at then
    if hold == 0 and info.gunrange == plan.sight then tap = KEY_SHOOT end
    plan = nil
  end
  return { holdkeys = hold, tapkeys = tap }
end

function brain.close(info) end

return brain
