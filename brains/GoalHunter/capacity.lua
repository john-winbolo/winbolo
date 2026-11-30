-- =========================================================================
-- GoalHunter/capacity.lua — how many GoalHunter bots this machine can run
-- at full strength. The engine calls Brain.capacity(machine, measured) once
-- when the brain loads (see tests/README.md, "Brain capacity"); init.lua
-- sets Brain.capacity to M.capacity. It lives in its own module so that
-- Brain.think, which is at Lua's 60-upvalue cap, gains no upvalue.
--
-- machine: cpu_name, logical_cores, physical_cores, speed_1t,
--          speed_all, scaling, worker_threads, on_battery, version.
--          speed_1t is 0 when the CPU speed test has not run here yet.
-- measured: nil for now (think times per bot count, not measured yet).
--
-- The answer (C.CAPACITY_V2 false): physical cores, scaled by how fast one
-- core is next to the reference machine (C.CAPACITY_REF_1T, a 4-core
-- i5-6600 scores about 25,000), times C.CAPACITY_K, rounded down and
-- clamped to 1..16.
--
-- The answer (C.CAPACITY_V2 true): the largest bot count N in 1..16 whose
-- per-bot target, in Ryzen 5 5600 ms, is at least C.CAPACITY_V2_BOT_MS
-- (see constants.lua, CAPACITY_V2); 1 when none is.
--
-- With no speed test result it returns nil, and the engine uses its
-- default (logical cores - 1, at least 1).
--
-- M.capacity_bands(machine, measured) gives two answers: full (the same
-- number as M.capacity) and less, the top of the lobby's "less capacity"
-- band: floor(x * C.CAPACITY_LESS_MULT) for x the raw answer before it is
-- rounded down (with C.CAPACITY_V2, the largest N whose per-bot target
-- times C.CAPACITY_LESS_MULT is at least C.CAPACITY_V2_BOT_MS). Both are
-- clamped to 1..16, and less is never below full. init.lua sets
-- Brain.capacity_bands to it; the engine asks it for less only.
-- =========================================================================

local C = require("constants")

local M = {}

local CAPACITY_MIN = 1
local CAPACITY_MAX = 16

-- C.CAPACITY_V2: the per-bot target T(N) on this machine, in ms, and the
-- same target in Ryzen 5 5600 ms (T(N) / s).
local function v2_target(s, runners, n)
  local b = (tonumber(C.CAPACITY_V2_TICK_MS) or 20)
          - (tonumber(C.CAPACITY_V2_SERIAL_MS) or 0) * s
          - (tonumber(C.CAPACITY_V2_RESERVE_MS) or 0)
          - (tonumber(C.CAPACITY_V2_SAFETY_MS) or 0)
  if b < 1 then b = 1 end
  local t = b * runners / n
  if t > b then t = b end
  return t, t / s
end
M.v2_target = v2_target

-- mult scales the per-bot target before it is checked (1 for the full
-- answer, C.CAPACITY_LESS_MULT for the top of the less band).
local function capacity_v2(machine, speed1t, mult)
  local ref = tonumber(C.CAPACITY_V2_REF_1T) or 0
  local need = tonumber(C.CAPACITY_V2_BOT_MS) or 0
  if ref <= 0 or need <= 0 then return nil end
  local workers = tonumber(machine.worker_threads) or 0
  local runners = workers > 0 and workers + 1
                  or tonumber(machine.logical_cores) or 0
  if runners <= 0 then runners = tonumber(machine.physical_cores) or 0 end
  if runners <= 0 then return nil end
  local s = ref / speed1t
  local best = CAPACITY_MIN
  for n = CAPACITY_MIN, CAPACITY_MAX do
    local _, desk = v2_target(s, runners, n)
    if desk * mult >= need then best = n end
  end
  return best
end

local function clamp(n)
  if n < CAPACITY_MIN then n = CAPACITY_MIN end
  if n > CAPACITY_MAX then n = CAPACITY_MAX end
  return n
end

-- The less band's multiplier: C.CAPACITY_LESS_MULT, never below 1.
local function less_mult()
  local m = tonumber(C.CAPACITY_LESS_MULT) or 1
  if m < 1 then m = 1 end
  return m
end

function M.capacity(machine, measured)
  if type(machine) ~= "table" then return nil end
  local physical = tonumber(machine.physical_cores) or 0
  local speed1t = tonumber(machine.speed_1t) or 0
  if C.CAPACITY_V2 then
    if speed1t <= 0 then return nil end
    return capacity_v2(machine, speed1t, 1)
  end
  local ref = tonumber(C.CAPACITY_REF_1T) or 0
  local k = tonumber(C.CAPACITY_K) or 0
  if physical <= 0 or speed1t <= 0 or ref <= 0 then return nil end
  return clamp(math.floor(physical * (speed1t / ref) * k))
end

-- full, less: see the top of this file. nil, nil with no answer.
function M.capacity_bands(machine, measured)
  local full = M.capacity(machine, measured)
  if full == nil then return nil, nil end
  local mult = less_mult()
  local less
  if C.CAPACITY_V2 then
    less = capacity_v2(machine, tonumber(machine.speed_1t), mult) or full
  else
    local x = (tonumber(machine.physical_cores) or 0)
            * ((tonumber(machine.speed_1t) or 0)
               / (tonumber(C.CAPACITY_REF_1T) or 1))
            * (tonumber(C.CAPACITY_K) or 0)
    less = clamp(math.floor(x * mult))
  end
  if less < full then less = full end
  return full, less
end

return M
