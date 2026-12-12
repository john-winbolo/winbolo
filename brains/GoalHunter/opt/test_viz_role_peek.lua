-- =========================================================================
-- test_viz_role_peek.lua -- standalone unit test (2026-12-12) for
-- C.BRAIN_DEBUG_NO_FEEDBACK in the pill-role viz layers.
--
-- PP.role_of writes a 60 s role cache on the pill (role, role_tick). The
-- pill_roles viz (PP.draw_roles) and the pill_portfolio viz
-- (pill_table.draw) called it without peek, so a -brain-debug game moved
-- the cache refresh times, and the reposition scan saw other roles than
-- the same game without debug (replay r01_g05_oil, bot 2, brain tick
-- 42662: APPROVED pill#9 against BID pill#14). Checks:
--   1. knob on: both viz layers leave role and role_tick unchanged;
--   2. knob off (old path): both viz layers write the cache.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_viz_role_peek.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function() end })
_G.BRAIN_DEBUG_MODE = true
package.loaded["cpathfinder"] = setmetatable({ influence_at = function() return 0 end },
  { __index = function() return function() return 0 end end })

local C  = require("constants")
local PP = require("pill_portfolio")
local PT = require("pill_table")
PP.classify = function() return "front" end

local pass, fail = 0, 0
local function check(name, cond, extra)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print("  FAIL " .. name .. (extra and ("  (" .. tostring(extra) .. ")") or "")) end
end

local noop = function() end
local viz = { is_on = function() return true end, rect = noop, text = noop,
              circle = noop, hud_text = noop, line = noop }

local function fresh_world()
  return { pills = {
    [1] = { mx = 10, my = 10, owner = "friendly", health = 15 },                       -- no cache
    [2] = { mx = 20, my = 20, owner = "friendly", health = 15, role = "back", role_tick = 0 }, -- stale cache
  } }
end
local TICK = 10000   -- past PILL_ROLE_REEVAL_TICKS, so pill 2 is stale
local state = { tick = TICK }
local info = { tankx = 0, tanky = 0, player_number = 0 }

check("knob default is on", C.BRAIN_DEBUG_NO_FEEDBACK == true)

print("1. knob on: viz layers do not write the role cache")
local w = fresh_world()
PP.draw_roles(viz, w, TICK)
pcall(PT.draw, viz, w, state, info)
check("1: pill 1 role not set", w.pills[1].role == nil, w.pills[1].role)
check("1: pill 1 role_tick not set", w.pills[1].role_tick == nil, w.pills[1].role_tick)
check("1: pill 2 role kept", w.pills[2].role == "back", w.pills[2].role)
check("1: pill 2 role_tick kept", w.pills[2].role_tick == 0, w.pills[2].role_tick)

print("2. knob off: draw_roles writes the cache (old path)")
C.BRAIN_DEBUG_NO_FEEDBACK = false
w = fresh_world()
PP.draw_roles(viz, w, TICK)
check("2: pill 1 role set", w.pills[1].role == "front", w.pills[1].role)
check("2: pill 2 role_tick moved", w.pills[2].role_tick == TICK, w.pills[2].role_tick)

print("2b. knob off: pill_table.draw writes the cache (old path)")
w = fresh_world()
local ok, err = pcall(PT.draw, viz, w, state, info)
check("2b: pill_table.draw ran", ok, err)
check("2b: pill 1 role set", w.pills[1].role == "front", w.pills[1].role)
C.BRAIN_DEBUG_NO_FEEDBACK = true

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
