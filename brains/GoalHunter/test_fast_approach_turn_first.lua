-- =========================================================================
-- test_fast_approach_turn_first.lua — standalone unit tests (2026-12-13) for
-- C.FAST_APPROACH_TURN_FIRST (steering.fast_approach_turn_first, the gate
-- used by the attack_pill `approach` FAST_APPROACH throttle and by
-- in_range_position's FAST_APPROACH copy).
--
-- Andrew 2026-12-13 (hvm8 g10 bot1 t=2761-2926): after a swerve the tank
-- faced away from its standoff and the fast approach held KEY_FASTER while
-- it turned, so it drove one wide loop at speed 36-60 and then turned on the
-- spot inside pill range. With the knob on, while the heading error to the
-- move target is over FAST_APPROACH_TURN_FIRST_DEG = 32 direction units, the
-- tank brakes and turns (no KEY_FASTER). One log line per on / off change.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_fast_approach_turn_first.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end
local logged = {}
package.loaded["print2"] = function(s) logged[#logged + 1] = s end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.BUILDMODE_FARM = _G.BUILDMODE_FARM or 1

local C = require("constants")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

local S = require("steering")

-- ── Knobs ─────────────────────────────────────────────────────────────────
print("knobs")
check("FAST_APPROACH_TURN_FIRST on (HELM)", C.FAST_APPROACH_TURN_FIRST == true)
check("FAST_APPROACH_TURN_FIRST_DEG = 32", C.FAST_APPROACH_TURN_FIRST_DEG == 32,
      C.FAST_APPROACH_TURN_FIRST_DEG)
for _, p in ipairs({ "keel", "mast" }) do
  check(p .. ": FAST_APPROACH_TURN_FIRST off", C.PRESETS[p].FAST_APPROACH_TURN_FIRST == false)
end
local names = {}
for _, n in ipairs(require("pool_render").C_NAMES or {}) do names[n] = true end
check("in pool_render C_NAMES",
      names.FAST_APPROACH_TURN_FIRST and names.FAST_APPROACH_TURN_FIRST_DEG)

-- ── Gate ──────────────────────────────────────────────────────────────────
print("gate")
local function info(spd) return { tankx = 119 * 256, tanky = 113 * 256, speed = spd, direction = 140 } end
local st = { tick = 2761 }
local g = { kind = "attack_pill", substate = "approach", mx = 128, my = 113 }
_G.BRAIN_DEBUG_MODE = true
check("facing away (err 76): turn first", S.fast_approach_turn_first(st, g, info(36), 76, "approach") == true)
if HAS_PRINT2 then
  check("on logged once", #logged == 1 and logged[1]:find("^FAST_APPROACH_TURN_FIRST on t=2761 where=approach") ~= nil,
        logged[1])
  check("on line has err and spd", logged[1]:find("err=76") and logged[1]:find("spd=36"), logged[1])
end
st.tick = 2762
check("still over (err 40): turn first", S.fast_approach_turn_first(st, g, info(20), 40, "approach") == true)
if HAS_PRINT2 then
  check("no repeat line while on", #logged == 1, #logged)
end
st.tick = 2763
check("at the limit (err 32): drive", S.fast_approach_turn_first(st, g, info(4), 32, "approach") == false)
if HAS_PRINT2 then
  check("off logged once", #logged == 2 and logged[2]:find("^FAST_APPROACH_TURN_FIRST off t=2763") ~= nil, logged[2])
end
st.tick = 2764
check("lined up (err 3): drive", S.fast_approach_turn_first(st, g, info(8), 3, "approach") == false)
if HAS_PRINT2 then
  check("no repeat line while off", #logged == 2, #logged)
end
local g2 = { kind = "attack_pill", substate = "in_range_position", mx = 128, my = 113 }
check("in_range copy: err 33 turns first", S.fast_approach_turn_first(st, g2, info(30), 33, "in_range") == true)
if HAS_PRINT2 then
  check("in_range line names where", #logged == 3 and logged[3]:find("where=in_range") ~= nil, logged[3])
end

-- ── Knob off: never ───────────────────────────────────────────────────────
print("knob off")
C.FAST_APPROACH_TURN_FIRST = false
local g3 = { kind = "attack_pill", substate = "approach", mx = 128, my = 113 }
local n0 = #logged
check("off: err 128 still drives", S.fast_approach_turn_first(st, g3, info(40), 128, "approach") == false)
check("off: no line", #logged == n0, #logged)
C.FAST_APPROACH_TURN_FIRST = true
_G.BRAIN_DEBUG_MODE = nil

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
