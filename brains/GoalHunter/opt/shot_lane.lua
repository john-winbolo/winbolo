-- shot_lane.lua: which squares of a tank shell's path the engine tests, and
-- whether that shell reaches a pill square.
--
-- The square list from cpf.simulate_shot_angle / cpf.simulate_shot
-- (brain_pathfinder.c simulate_shot_walk) starts with the shooter's own
-- square, then the spawn square when it is a different square, then every
-- square the shell moves into. The engine (shells.c) tests the square under
-- the shell after each move, from the spawn point on. So the tank's own square
-- is not tested when the spawn square is a different square, and the spawn
-- square IS tested. When the tank and the spawn point are in the same square,
-- that square is the spawn square and the engine tests it.
--
-- hvm18 g42 (Bobs Country Bunker, p0, brain 5150): the shell spawned in forest
-- (138,129) and landed on it at once. The shot record put the tank in that
-- square too, so the shot check skipped it as the muzzle square, counted the
-- shell on pill #0, and the kill lock swerved p0 away
-- (C.SHOT_CHECK_SPAWN_SQUARE).
local C = require("constants")
local U = require("util")

local M = {}

local function rd(x)
  if x >= 0 then return math.floor(x + 0.5) end
  return -math.floor(-x + 0.5)
end

-- The spawn square of a tank shell fired from (wx, wy) (world units) at gun
-- angle a (brad). Same steps as shot_tracker.make_shot: the engine spawns the
-- shell at tank + 5 * (round(speed * cos), round(speed * sin)).
function M.spawn_sq(wx, wy, a)
  local b = ((a or 0) - 64) % 256
  local r = b * (2 * math.pi / 256)
  local sp = C.SHELL_SPEED
  local sx = wx + 5 * rd(sp * math.cos(r))
  local sy = wy + 5 * rd(sp * math.sin(r))
  return math.floor(sx / 256), math.floor(sy / 256)
end

-- The index in path of the first square the engine tests: 2 when path[1]
-- (the tank's square) is not the spawn square (smx, smy), else 1.
function M.first_tested(path, smx, smy)
  local t = path and path[1]
  if t and (t.mx ~= smx or t.my ~= smy) then return 2 end
  return 1
end

-- True when the shell on path reaches square (pmx, pmy) before a forest, a
-- building, a half-built wall or another live pill stops it. (smx, smy): the
-- spawn square (M.spawn_sq). world: the brain world (live pills).
function M.reaches(world, path, pmx, pmy, smx, smy)
  if not path then return false end
  local first = M.first_tested(path, smx, smy)
  for i, t in ipairs(path) do
    if t.mx == pmx and t.my == pmy then return true end
    if i >= first then
      local tt = U.ttype(t.mx, t.my)
      if tt == C.T_FOREST or tt == C.T_BUILDING or tt == C.T_HALFBUILD then
        return false
      end
      local plist = world and world.pill_at and world.pill_at[t.my * 256 + t.mx]
      if plist then
        for _, e in ipairs(plist) do
          local p = e.id and world.pills and world.pills[e.id]
          if p and not p.in_tank and (p.health or 0) > 0
             and p.mx == t.mx and p.my == t.my then
            return false
          end
        end
      end
    end
  end
  return false
end

return M
