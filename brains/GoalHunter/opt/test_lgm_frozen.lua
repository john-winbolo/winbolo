-- =========================================================================
-- test_lgm_frozen.lua -- standalone unit tests (2026-12-05) for
-- lgm_bless.update_frozen / update_stranded with C.LGM_FROZEN_FETCH.
--
-- The case (shakedown 20261205_184430 oil, bot1): the builder parachuted
-- onto our own pill square (120,129). lgm.c lets him walk only inside it
-- (onTop), so he stood on its west edge, x = 30720. The brain read him at
-- lgmGetMX/PX (x - 1, y - 2, rounded down to 16 wu) = (30704,33264), one
-- pixel into road square (119,129). The walk sim from there found a way
-- home, the stranded flag cleared, and the bot waited 32,000 ticks.
--
-- The walk sim here is a stub that always finds a way (as it did in the
-- game). No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_lgm_frozen.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
_G.print2 = _G.print2 or function() end
_G.BUILDMODE_FARM, _G.BUILDMODE_ROAD, _G.BUILDMODE_BUILD = 1, 2, 3
_G.BUILDMODE_PBOX, _G.BUILDMODE_MINE = 4, 5

local C  = require("constants")
local LB = require("lgm_bless")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

print("knobs")
check("on by default", C.LGM_FROZEN_FETCH == true)
check("150 ticks", C.LGM_FROZEN_TICKS == 150)
check("release 384 wu", C.LGM_FROZEN_RELEASE_WU == 384)
check("keel off", C.PRESETS.keel.LGM_FROZEN_FETCH == false)
check("mast off", C.PRESETS.mast.LGM_FROZEN_FETCH == false)
local PR = require("pool_render")
local named = false
for _, n in ipairs(PR.C_NAMES) do if n == "LGM_FROZEN_FETCH" then named = true end end
check("in pool_render C_NAMES", named)

-- The walk home always works from the reported place (the game's verdict).
_G.cpf_lgm_travel_ticks = function() return 199 end

local info = { man_x = 30704, man_y = 33264,
               tankx = 115 * 256 + 128, tanky = 140 * 256 + 128 }
local function mkstate() return { builder = {} } end
local function step(st, now, ibd)
  LB.update_stranded(st, info, bit.rshift(info.man_x, 8), bit.rshift(info.man_y, 8),
                     115, 140, 15, now, ibd or false)
end

print("frozen on the pill edge (the game)")
local st = mkstate()
for t = 34408, 34408 + 149 do step(st, t) end
check("not stranded before 150 still ticks", not st.lgm_stranded, st.lgm_stranded)
step(st, 34408 + 150)
check("stranded at 150 still ticks", st.lgm_stranded == true, st.lgm_stranded)
check("factors say frozen", st._lgm_stranded_factors and st._lgm_stranded_factors.frozen == true)
for t = 34559, 36000 do step(st, t) end
check("recheck does not clear while frozen", st.lgm_stranded == true, st.lgm_stranded)

print("slide along the pill edge as the tank comes near")
info.man_y = 33008                         -- the second freeze, (119,128)
step(st, 36001)
check("a 256 wu slide keeps the latch", st.lgm_stranded == true and st._lgm_frozen.latched == true)
for t = 36002, 36200 do step(st, t) end
check("still stranded", st.lgm_stranded == true)

print("he walks away for real")
info.man_x = 30704 - 400
step(st, 36201)
check("release past 384 wu", not st._lgm_frozen.latched)
for t = 36202, 36260 do info.man_x = info.man_x - 3; step(st, t) end
check("recheck clears the flag once he walks", st.lgm_stranded == nil, st.lgm_stranded)

print("a walking builder is never frozen")
st = mkstate()
info.man_x, info.man_y = 30000, 33000
for t = 1000, 3000 do
  if t % 5 == 0 then info.man_x = info.man_x + 16 end
  step(st, t)
end
check("not stranded", not st.lgm_stranded, st.lgm_stranded)
check("no latch", not st._lgm_frozen.latched)

print("a job (20 ticks still) is not frozen")
st = mkstate()
for t = 1000, 1100 do
  if t % 40 >= 20 then info.man_x = info.man_x + 1 end
  step(st, t)
end
check("not stranded", not st.lgm_stranded, st.lgm_stranded)

print("a gap in the calls starts the count again")
st = mkstate()
info.man_x, info.man_y = 30704, 33264
for t = 100, 200 do step(st, t) end
for t = 300, 400 do step(st, t) end        -- 100-tick gap (in the tank)
check("not frozen after 101 + 101 ticks with a gap", not st.lgm_stranded, st.lgm_stranded)
for t = 401, 450 do step(st, t) end
check("frozen once 150 ticks run on", st.lgm_stranded == true)

print("through the build-dispatch carve-out")
st = mkstate()
for t = 100, 250 do step(st, t, true) end
check("frozen in a build dispatch: stranded", st.lgm_stranded == true)

print("knob off: the old way (the bug)")
C.LGM_FROZEN_FETCH = false
st = mkstate()
for t = 100, 2000 do step(st, t) end
check("never stranded", not st.lgm_stranded, st.lgm_stranded)
check("no frozen record", st._lgm_frozen == nil)
C.LGM_FROZEN_FETCH = true

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
