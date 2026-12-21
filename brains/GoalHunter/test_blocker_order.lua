-- =========================================================================
-- test_blocker_order.lua -- standalone unit tests (2026-12-20) for
-- C.BLOCKER_BUILD_CLOSEST_FIRST (Andrew: "we should build blockers from
-- closest to pill to outer to avoid this").
-- Debug series 20261220_191007_1 (hvm23 r01_g05_chew) p0: plan walls
-- (122,109) and (121,108) went up first, the extra cover wall (123,110)
-- last, next to the angry pills (126,111)/(125,111); pill (125,111) killed
-- the builder there at engine 9120.
-- Checks: pill_cover.order_closest_first (closest first, stable ties, the
-- adjacent-friendly-pill squares last, no change reported when already in
-- order), the g05 case, and the BLOCKER_ORDER log line. No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_blocker_order.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end
local LOG = {}
local function cap(...)
  local t = {}
  for i = 1, select("#", ...) do t[#t + 1] = tostring((select(i, ...))) end
  LOG[#LOG + 1] = table.concat(t, "")
end
package.loaded["print2"] = cap
_G.print2 = cap

local C  = require("constants")
local PC = require("pill_cover")

local pass, fail = 0, 0
local function check(name, ok)
  if ok then pass = pass + 1 else fail = fail + 1 end
  print((ok and "PASS " or "FAIL ") .. name)
end

local function sq(mx, my, adj) return { mx = mx, my = my, adj_friendly = adj } end
local function text(list)
  local t = {}
  for i, p in ipairs(list) do t[i] = string.format("(%d,%d)", p.mx, p.my) end
  return table.concat(t, ",")
end

-- 1. The knob: on for HELM, off in the keel and mast presets.
check("knob on by default", C.BLOCKER_BUILD_CLOSEST_FIRST == true)
check("keel preset off", C.PRESETS and C.PRESETS.keel
  and C.PRESETS.keel.BLOCKER_BUILD_CLOSEST_FIRST == false)
check("mast preset off", C.PRESETS and C.PRESETS.mast
  and C.PRESETS.mast.BLOCKER_BUILD_CLOSEST_FIRST == false)

-- 2. The g05 case: pill (125,111); plan walls first, the extra cover last.
do
  local list = { sq(122, 109), sq(121, 108), sq(123, 110) }
  local out, changed = PC.order_closest_first(list, 125, 111, true)
  check("g05: closest wall first", text(out) == "(123,110),(122,109),(121,108)")
  check("g05: reported changed", changed == true)
  check("g05: input list kept", text(list) == "(122,109),(121,108),(123,110)")
end

-- 3. Already in order: nothing changes.
do
  local list = { sq(10, 11), sq(10, 13), sq(14, 10) }
  local out, changed = PC.order_closest_first(list, 10, 10, true)
  check("in order: same order", text(out) == "(10,11),(10,13),(14,10)")
  check("in order: not changed", changed == false)
end

-- 4. Ties keep the list order (stable).
do
  local list = { sq(12, 10), sq(10, 12), sq(8, 10), sq(10, 11) }
  local out = PC.order_closest_first(list, 10, 10, true)
  check("ties stable", text(out) == "(10,11),(12,10),(10,12),(8,10)")
end

-- 5. A square next to a friendly pill goes last when adj_last is set,
--    and sorts by distance only when it is not.
do
  local list = { sq(10, 11, true), sq(10, 13), sq(10, 12) }
  local out = PC.order_closest_first(list, 10, 10, true)
  check("adj_last: adjacent square last", text(out) == "(10,12),(10,13),(10,11)")
  local out2 = PC.order_closest_first(list, 10, 10, false)
  check("no adj_last: distance only", text(out2) == "(10,11),(10,12),(10,13)")
end

-- 6. Empty and nil lists.
do
  local out, changed = PC.order_closest_first({}, 1, 1, true)
  check("empty list", #out == 0 and changed == false)
  local out2 = PC.order_closest_first(nil, 1, 1, true)
  check("nil list", #out2 == 0)
end

-- 7. The log line (source copy only).
if HAS_PRINT2 then
  LOG = {}
  local before = { sq(122, 109), sq(121, 108), sq(123, 110) }
  local after = PC.order_closest_first(before, 125, 111, true)
  PC.log_blocker_order(1650, 125, 111, "build_walls", before, after)
  check("log line", LOG[1] == "BLOCKER_ORDER t=1650 pill=(125,111) where=build_walls"
    .. " before=[(122,109),(121,108),(123,110)] after=[(123,110),(122,109),(121,108)]")
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
