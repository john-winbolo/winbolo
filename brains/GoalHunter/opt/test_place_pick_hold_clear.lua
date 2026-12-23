-- =========================================================================
-- test_place_pick_hold_clear.lua -- standalone unit test (2026-12-13) for
-- the PLACE_PICK_HOLD clear (goals.lua M.place_pick_hold_tick): the held
-- place tile (state._pph) is dropped when we place a pill (carried count
-- goes down while alive) or when the place goal ends.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_place_pick_hold_clear.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local C = require("constants")
_G.TERRAIN_MASK = 0x0F
_G.TERRAIN_MINE_FLAG = 0x40
_G.get_terrain = function() return C.T_GRASS end
_G.BRAIN_DEBUG_MODE = true
package.loaded["print2"] = setmetatable({}, {
  __call = function(_, s) _G._last_p2 = s end,
  __index = function() return function() end end })

local G = require("goals")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print("  FAIL " .. name .. (got ~= nil and ("  got=" .. tostring(got)) or "")) end
end

local function place_goal() return { kind = "place_pill_strategic", mx = 10, my = 10 } end
local function held() return { mx = 10, my = 10 } end
-- Run ticks: each step = { carried, goal kind or table }.
local function ticks(st, steps)
  for i, s in ipairs(steps) do
    st.goal = type(s[2]) == "table" and s[2] or { kind = s[2] }
    G.place_pick_hold_tick(st, { carried_pills = s[1] }, i)
  end
end

print("knob")
check("PLACE_PICK_HOLD default true", C.PLACE_PICK_HOLD == true)

print("(a) placed")
local st = { _pph = held() }
ticks(st, { { 2, place_goal() }, { 2, place_goal() } })
check("held kept while carrying and placing goal", st._pph ~= nil)
_G._last_p2 = nil
ticks(st, { { 1, place_goal() } })
check("carried 2 -> 1: cleared", st._pph == nil)
if HAS_PRINT2 then
  check("print2 why=placed", _G._last_p2 and _G._last_p2:find("PLACE_PICK_HOLD_CLEAR t=1 held=%(10,10%) why=placed") ~= nil, _G._last_p2)
end
st = { _pph = held() }
ticks(st, { { 3, "capture_base" }, { 2, "capture_base" } })
check("placed under another goal: cleared", st._pph == nil)
st = { _pph = held() }
ticks(st, { { 1, place_goal() }, { 2, place_goal() } })
check("carried goes up: kept", st._pph ~= nil)
st = { _pph = held() }
ticks(st, { { 2, place_goal() } })
st._pph_carry = nil   -- the dead-tick block
ticks(st, { { 0, place_goal() } })
check("pills lost on a death (carry reset): not placed", st._pph ~= nil)

print("(b) goal end")
st = { _pph = held() }
_G._last_p2 = nil
ticks(st, { { 1, place_goal() }, { 1, "explore" } })
check("place goal -> explore: cleared", st._pph == nil)
if HAS_PRINT2 then
  check("print2 why=goal_end", _G._last_p2 and _G._last_p2:find("why=goal_end") ~= nil, _G._last_p2)
end
st = { _pph = held() }
ticks(st, { { 1, place_goal() }, { 1, "none" } })
check("place goal -> none (done/failed/death): cleared", st._pph == nil)
st = { _pph = held() }
ticks(st, { { 1, place_goal() }, { 1, { kind = "place_pill_strategic", mx = 11, my = 12 } } })
check("place goal -> new place goal: kept (scan's own pick)", st._pph ~= nil)
st = { _pph = held() }
ticks(st, { { 1, "explore" }, { 1, "refuel" } })
check("goal change not from a place goal: kept", st._pph ~= nil)

print("knob off: no clear")
local was = C.PLACE_PICK_HOLD
C.PLACE_PICK_HOLD = false
st = { _pph = held() }
ticks(st, { { 2, place_goal() }, { 1, "explore" } })
check("knob off: kept", st._pph ~= nil)
C.PLACE_PICK_HOLD = was

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
