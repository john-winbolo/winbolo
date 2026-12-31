-- standoff_converge.lua: C.STANDOFF_CONVERGE_CHARGE (2026-12-16).
--
-- The attack_pill charge (steering.lua) turns the gun onto the pill and drives
-- along it. The hull moves in 16 directions only (utilGet16Dir), so a charge
-- from an approach point a little to the side of the standoff point drives
-- straight down the approach line and never closes the side error.
-- hvm18 g42 p0 brain 6700 (Bobs Country Bunker): standoff point
-- (140.02,129.12), approach (140.2,126.9). The charge fired from x 140.25 and
-- 140.45; only x 139.0 to 140.05 is clear there, so the shells landed on
-- forest (140,129) and building (140,131).
--
-- M.heading answers, each charge tick, whether the charge must leave its line:
-- it finds the point E where the move line the charge would hold passes
-- nearest the standoff point and test-fires from E (shot_lane.reaches:
-- terrain and live pills). A clear shot from E: no change. A blocked one, while
-- the shot from the standoff point itself is clear: the next 16-direction move
-- on the standoff point's side, until the shot from E is clear. No new number.
local U   = require("util")
local cpf = require("cpathfinder")
local SL  = require("shot_lane")

local M = {}

-- The engine's utilGet16Dir: the nearest multiple of 16 brad, a value on the
-- boundary (c + 8) going to c.
local function dir16(a)
  a = a % 256
  return (math.ceil((a - 8) / 16) * 16) % 256
end
M.dir16 = dir16

-- Unit move vector of brad b (0 north, 64 east, 128 south; y grows south).
local function unit(b)
  local r = b * (2 * math.pi / 256)
  return math.sin(r), -math.cos(r)
end

-- Does a shell fired from (wx, wy) (world units) at the aim point (aim_tx,
-- aim_ty) (tile units) reach the pill square?
local function clear_from(world, info, goal, wx, wy, aim_tx, aim_ty)
  local ix, iy = math.floor(wx + 0.5), math.floor(wy + 0.5)
  local a = U.aim_at_f(ix / 256.0, iy / 256.0, aim_tx, aim_ty)
  local path = cpf.simulate_shot_angle(ix, iy, a, cpf.SHOT_TANK, info.gunrange or 14)
  local smx, smy = SL.spawn_sq(ix, iy, a)
  return SL.reaches(world, path, goal.mx, goal.my, smx, smy)
end

-- heading(info, world, goal, swx, swy, aim_tx, aim_ty, aim_dir)
--   swx, swy: the standoff point (world units); aim_tx, aim_ty: the aim point
--   (tile units); aim_dir: the gun angle the charge holds now (brad).
-- Returns the brad to turn to and drive along, or nil (keep the plain charge),
-- and a reason word for the log.
function M.heading(info, world, goal, swx, swy, aim_tx, aim_ty, aim_dir)
  local tx, ty = info.tankx, info.tanky
  local q = dir16(aim_dir)
  local ux, uy = unit(q)
  local dx, dy = swx - tx, swy - ty
  local lam = dx * ux + dy * uy
  if lam <= 0 then return nil, "past" end
  local ex, ey = tx + lam * ux, ty + lam * uy
  if clear_from(world, info, goal, ex, ey, aim_tx, aim_ty) then return nil, "clear" end
  if not clear_from(world, info, goal, swx, swy, aim_tx, aim_ty) then
    return nil, "standoff_blocked"
  end
  local cross = ux * dy - uy * dx
  if cross == 0 then return nil, "on_line" end
  return (q + (cross > 0 and 16 or -16)) % 256, "side"
end

-- The fire test of the charge: a shell from the tank at gun angle angle_f
-- reaches the pill square (shot_lane.reaches).
function M.fire_clear(world, info, goal, path, angle_f)
  local smx, smy = SL.spawn_sq(info.tankx, info.tanky, angle_f)
  return SL.reaches(world, path, goal.mx, goal.my, smx, smy)
end

return M
