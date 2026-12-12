-- lgm_return_driver.lua -- the enemy tank for the lgm_return_snipe arenas.
--
-- It never shoots and never sends its builder: the arena orders the builder
-- out with game.builder_order. It only drives, and only when the arena says
-- so through game.bot_init(p, { drive = <plan>, job = <n> }), which rebuilds
-- the global BRAIN_INIT and calls brain.on_init.
--
-- Plans (headings in brads: 0 north, 64 east, 128 south, 192 west):
--   stop   no keys; the tank rolls to a stop
--   south  accelerate, hold heading south
--   dodge  south for DODGE_TICKS brain ticks, then turn to east and keep going
--          (the arena starts the plan when the man reaches his work square,
--          about 20 brain ticks before he walks home)
--   park   no keys (the control: the man walks home to a tank that stands)
--
-- A new job number restarts the plan's clock.

local brain = {}

local SOUTH, EAST = 128, 64
local TOL = 4
local DODGE_TICKS = 25

local plan, job, t0, t = "stop", nil, 0, 0

local function read_init(tb)
  if type(tb) ~= "table" then return end
  local p = tb.drive and tostring(tb.drive) or plan
  local j = tb.job and tostring(tb.job) or job
  if p ~= plan or j ~= job then
    plan, job, t0 = p, j, t
    print(string.format("[lgm_return_driver] t=%d plan=%s job=%s", t, plan, tostring(job)))
  end
end

function brain.on_init(tb) read_init(tb) end

local function steer(info, heading)
  local d = (heading - info.direction) % 256
  if d > 128 then d = d - 256 end
  local keys = KEY_FASTER
  if d > TOL then keys = keys + KEY_TURNRIGHT
  elseif d < -TOL then keys = keys + KEY_TURNLEFT end
  return keys
end

function brain.open(info)
  print("[lgm_return_driver] open player " .. tostring(info.player_number))
end

function brain.think(info)
  t = t + 1
  read_init(BRAIN_INIT)
  local keys = 0
  if plan == "south" then
    keys = steer(info, SOUTH)
  elseif plan == "dodge" then
    keys = steer(info, (t - t0) < DODGE_TICKS and SOUTH or EAST)
  end
  return { holdkeys = keys, tapkeys = 0 }
end

function brain.close(info) end

return brain
