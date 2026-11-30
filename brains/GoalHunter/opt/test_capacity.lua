-- =========================================================================
-- test_capacity.lua — standalone unit tests for Brain.capacity
-- (capacity.lua, knobs C.CAPACITY_K, C.CAPACITY_REF_1T and C.CAPACITY_V2).
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_capacity.lua
-- or with any lua on PATH. The same file is in opt/, run the same way there.
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C = require("constants")
local cap = require("capacity").capacity

local failures = 0
local function check(name, got, want)
  if got == want then
    print("PASS  " .. name)
  else
    failures = failures + 1
    print("FAIL  " .. name .. ": got " .. tostring(got) .. ", want " .. tostring(want))
  end
end

local function machine(physical, speed1t)
  return {
    cpu_name = "test", logical_cores = physical * 2, physical_cores = physical,
    speed_1t = speed1t, speed_all = speed1t * physical, scaling = physical,
    worker_threads = physical, on_battery = false, version = "test",
  }
end

check("knob CAPACITY_K is 1.5", C.CAPACITY_K, 1.5)
check("knob CAPACITY_REF_1T is 25000", C.CAPACITY_REF_1T, 25000)

-- The three bench machines (1-thread scores from the 2 s test).
check("Ryzen 5 5600: 6 x 31000 / 25000 x 1.5 = 11.16 -> 11", cap(machine(6, 31000)), 11)
check("Ryzen 5 5600: 6 x 33500 / 25000 x 1.5 = 12.06 -> 12", cap(machine(6, 33500)), 12)
check("i5-6600: 4 x 25000 / 25000 x 1.5 = 6", cap(machine(4, 25000)), 6)
check("i5-3317U: 2 x 16000 / 25000 x 1.5 = 1.92 -> 1", cap(machine(2, 16000)), 1)

-- Clamps.
check("very slow core clamps up to 1", cap(machine(1, 1000)), 1)
check("very fast machine clamps down to 16", cap(machine(64, 50000)), 16)

-- No answer (the engine then uses its default).
check("no speed test result gives nil", cap(machine(4, 0)), nil)
check("no physical cores gives nil", cap(machine(0, 25000)), nil)
check("no machine table gives nil", cap(nil, nil), nil)
check("measured is not needed", cap(machine(4, 25000), nil), 6)

-- CAPACITY_K scales the answer.
local k = C.CAPACITY_K
C.CAPACITY_K = 0.5
check("CAPACITY_K 0.5 gives 8 x 0.5 = 4", cap(machine(8, 25000)), 4)
C.CAPACITY_K = k

-- C.CAPACITY_V2 (off by default, so every case above is the old formula).
check("knob CAPACITY_V2 is off", C.CAPACITY_V2, false)
local function machine2(logical, physical, speed1t, workers)
  return {
    cpu_name = "test", logical_cores = logical, physical_cores = physical,
    speed_1t = speed1t, speed_all = speed1t * physical, scaling = physical,
    worker_threads = workers, on_battery = false, version = "test",
  }
end
local strong = machine2(12, 6, 30314, 11)  -- Ryzen 5 5600
local medium = machine2(4, 4, 23504, 3)    -- i5-6600 (.130)
local weak   = machine2(4, 2, 13070, 3)    -- i5-3317U (.58)
local lenovo = machine2(16, 8, 17675, 15)  -- Ryzen 7 5825U (.25)
check("off: Ryzen 5 5600 is 6 x 30314 / 25000 x 1.5 = 10", cap(strong), 10)
check("off: i5-6600 is 4 x 23504 / 25000 x 1.5 = 5", cap(medium), 5)
check("off: i5-3317U is 1", cap(weak), 1)
check("off: Ryzen 7 5825U is 8", cap(lenovo), 8)

C.CAPACITY_V2 = true
-- Server budget B = 20 - 0.05 s - 6 - 2; T(N) = min(B, B x runners / N).
check("v2: Ryzen 5 5600 at 16 bots has 8.96 ms >= 3.6 -> 16", cap(strong), 16)
check("v2: i5-6600 10 bots 3.70 ms, 11 bots 3.36 ms -> 10", cap(medium), 10)
check("v2: i5-3317U 5 bots 4.10 ms, 6 bots 3.42 ms -> 5", cap(weak), 5)
check("v2: Ryzen 7 5825U 16 runners, 6.96 ms at 16 -> 16", cap(lenovo), 16)
check("v2: no pool uses logical cores (4) -> 10",
      cap(machine2(4, 4, 23504, 0)), 10)
check("v2: one slow core still gives 1", cap(machine2(1, 1, 3000, 0)), 1)
check("v2: no speed test result gives nil", cap(machine2(4, 4, 0, 3)), nil)
check("v2: no cores gives nil", cap(machine2(0, 0, 23504, 0)), nil)
check("v2: no machine table gives nil", cap(nil, nil), nil)
local _, desk = require("capacity").v2_target(1.0, 12, 16)
check("v2: Ryzen 5 5600 target at 16 bots is 8.9625 ms",
      math.floor(desk * 10000 + 0.5), 89625)
-- CAPACITY_V2_BOT_MS 11 is the "full strength" cut.
local need = C.CAPACITY_V2_BOT_MS
C.CAPACITY_V2_BOT_MS = 11
check("v2 full: Ryzen 5 5600 -> 13", cap(strong), 13)
check("v2 full: i5-6600 -> 1", cap(medium), 1)
C.CAPACITY_V2_BOT_MS = need
C.CAPACITY_V2 = false
check("off again: i5-6600 is 5", cap(medium), 5)

-- capacity_bands: full (the same as capacity) and less, the top of the
-- "less capacity" band, floor(x x CAPACITY_LESS_MULT).
local bands = require("capacity").capacity_bands
local function both(m) local f, l = bands(m, nil); return tostring(f) .. "/" .. tostring(l) end
check("knob CAPACITY_LESS_MULT is 1.28", C.CAPACITY_LESS_MULT, 1.28)
check("bands: Ryzen 5 5600 x 10.91 -> 10, 13.97 -> 13", both(strong), "10/13")
check("bands: Ryzen 7 5825U x 8.48 -> 8, 10.86 -> 10", both(lenovo), "8/10")
check("bands: i5-6600 x 5.64 -> 5, 7.22 -> 7", both(medium), "5/7")
check("bands: i5-3317U x 1.57 -> 1, 2.01 -> 2", both(weak), "1/2")
check("bands: full is the same as capacity", select(1, bands(lenovo)), cap(lenovo))
check("bands: very fast machine clamps both to 16", both(machine(64, 50000)), "16/16")
check("bands: very slow core clamps both up to 1", both(machine(1, 1000)), "1/1")
check("bands: no speed test result gives nil", both(machine(4, 0)), "nil/nil")
check("bands: no machine table gives nil", both(nil), "nil/nil")
local lm = C.CAPACITY_LESS_MULT
C.CAPACITY_LESS_MULT = 0.5
check("bands: less is never below full", both(strong), "10/10")
C.CAPACITY_LESS_MULT = lm
C.CAPACITY_V2 = true
check("bands v2: i5-6600 10 bots 3.70 ms; x 1.28 -> 13", both(medium), "10/13")
check("bands v2: i5-3317U 5 bots; x 1.28 -> 7", both(weak), "5/7")
check("bands v2: Ryzen 5 5600 -> 16/16", both(strong), "16/16")
check("bands v2: no speed test result gives nil", both(machine2(4, 4, 0, 3)), "nil/nil")
C.CAPACITY_V2 = false
check("bands: capacity unchanged after the bands", cap(medium), 5)

if failures > 0 then
  print(failures .. " FAILED")
  os.exit(1)
end
print("all passed")
