-- =========================================================================
-- test_steer_margin_lag.lua -- standalone unit tests (2026-12-13) for
-- C.BUILDER_SEND_STEER_MARGIN_LAG (Andrew Dec 13, "lag-scaled it is!"):
-- the builder-send steer margin = min(BUILDER_SEND_STEER_MARGIN_WU 128,
-- BUILDER_SEND_STEER_MARGIN_MIN_WU 64 + 16 wu x lag ticks), lag ticks =
-- floor((ping_ms + 10) / 20).
--   0. knobs: on by default, 64 / 16 / 128, off in KEEL and MAST.
--   1. the formula at 0, 40, 100 and 200 ms, the cap, a bad ping.
--   2. knob off: the fixed margin at any ping.
--   3. one SEND_STEER_MARGIN log line per change.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_steer_margin_lag.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end
local LOG = {}
local cap = function(s) LOG[#LOG + 1] = s end
package.loaded["print2"] = cap
_G.print2 = cap
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = function() return os.clock() * 1e6 end
_G.BRAIN_TICKS_PER_SEC = _G.BRAIN_TICKS_PER_SEC or 50
_G.get_terrain = function() return 4 end
if not math.atan2 then math.atan2 = function(y, x) return math.atan(y, x) end end

local C = require("constants")
local D = require("danger")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end
local function m(ping) return D.steer_margin({ ping_ms = ping }, 1) end

print("0. knobs")
check("BUILDER_SEND_STEER_MARGIN_LAG on", C.BUILDER_SEND_STEER_MARGIN_LAG == true)
check("MIN_WU = 64", C.BUILDER_SEND_STEER_MARGIN_MIN_WU == 64)
check("LAG_SPEED_WU = 16", C.BUILDER_SEND_STEER_MARGIN_LAG_SPEED_WU == 16)
check("cap MARGIN_WU = 128", C.BUILDER_SEND_STEER_MARGIN_WU == 128)
check("keel off", C.PRESETS.keel.BUILDER_SEND_STEER_MARGIN_LAG == false)
check("mast off", C.PRESETS.mast.BUILDER_SEND_STEER_MARGIN_LAG == false)

print("1. formula")
check("0 ms = 64", m(0) == 64, m(0))
check("9 ms = 64 (0 lag ticks)", m(9) == 64, m(9))
check("10 ms = 80 (1 lag tick)", m(10) == 80, m(10))
check("40 ms = 96 (2 lag ticks)", m(40) == 96, m(40))
check("100 ms = 128 (5 lag ticks, at the cap)", m(100) == 128, m(100))
check("200 ms = 128 (10 lag ticks, capped)", m(200) == 128, m(200))
check("1000 ms = 128 (capped)", m(1000) == 128, m(1000))
check("ping nil = 64", D.steer_margin({}, 1) == 64, D.steer_margin({}, 1))
check("ping -50 = 64", m(-50) == 64, m(-50))
local old = C.BUILDER_SEND_STEER_MARGIN_WU
C.BUILDER_SEND_STEER_MARGIN_WU = 100
check("cap follows MARGIN_WU (100 at 200 ms)", m(200) == 100, m(200))
C.BUILDER_SEND_STEER_MARGIN_WU = 0
check("MARGIN_WU 0 = no margin", m(200) == 0, m(200))
C.BUILDER_SEND_STEER_MARGIN_WU = old

print("2. knob off")
C.BUILDER_SEND_STEER_MARGIN_LAG = false
check("off, 0 ms = 128", m(0) == 128, m(0))
check("off, 40 ms = 128", m(40) == 128, m(40))
C.BUILDER_SEND_STEER_MARGIN_LAG = true

print("3. log once per change")
for k in pairs(LOG) do LOG[k] = nil end
m(0); m(0); m(0)
local n0 = #LOG
m(40); m(40)
local n1 = #LOG
m(41)
local n2 = #LOG
check("no new line for the same margin and ping", n0 <= 1, n0)
if HAS_PRINT2 then
  check("one line when the margin changes", n1 == n0 + 1, n1 - n0)
  check("one line when only the ping changes", n2 == n1 + 1, n2 - n1)
  check("line format", LOG[n1] and LOG[n1]:find("SEND_STEER_MARGIN t=1 margin=96 ping=40 lag=2 cap=128", 1, true),
        LOG[n1])
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
