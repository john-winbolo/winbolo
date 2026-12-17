-- =========================================================================
-- test_pt2_dbl_need_builder.lua -- standalone unit tests (2026-12-09) for
-- PT2_DBL_NEED_BUILDER (pt2_dbl.lua M.qualifies).
--
-- Andrew's bug report: a bot went for double takes with no builder. With
-- the builder dead (man_status = LGM_DEAD) a double take whose plan must
-- build a blocker (a wall, or a carried pill to place) loses the discount;
-- one on blockers already standing keeps it.
--
--   * builder present + build needed      -> qualifies (discount kept)
--   * no builder + existing blockers only -> qualifies (discount kept)
--   * no builder + wall to build          -> no_builder_build_needed
--   * no builder + pill to place          -> no_builder_build_needed
--   * builder out on a job (LGM_MOVING)   -> qualifies
--   * no info (old callers)               -> qualifies
--   * knob off                            -> the old answer
--   * goals.lua and no_blitz pass info; presets and C_NAMES list the knob.
--
-- Run from this directory:
--   D:/Development/winbolo-combined/build/_deps/luajit_src-src/src/luajit.exe test_pt2_dbl_need_builder.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local C = require("constants")
local D = require("pt2_dbl")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print("  FAIL " .. name .. (got ~= nil and ("  got=" .. tostring(got)) or "")) end
end

local DEFAULT = C.PT2_DBL_NEED_BUILDER
check("HELM default on", DEFAULT == true)

-- a safe two-pill chain; walls / pills set per case
local function entry(walls, pills)
  return { safe = true, kills = 2, ids = { 1, 2 }, have = 0, need = 10,
           trees = 4, trees_need = walls * 2, walls = walls, pills = pills, carried = 1 }
end
local alive = { man_status = C.LGM_INTANK, armour = 40 }
local out   = { man_status = C.LGM_MOVING, armour = 40 }
local dead  = { man_status = C.LGM_DEAD, armour = 40 }

print("knob on")
C.PT2_DBL_NEED_BUILDER = true
check("builder present + wall to build: discount kept", D.qualifies(entry(1, 0), alive) == true)
check("builder present + pill to place: discount kept", D.qualifies(entry(0, 1), alive) == true)
check("builder out on a job + build: discount kept", D.qualifies(entry(1, 1), out) == true)
check("no builder + existing blockers only: discount kept", D.qualifies(entry(0, 0), dead) == true)
do
  local q, why = D.qualifies(entry(1, 0), dead)
  check("no builder + wall to build: no discount", q == false and why == "no_builder_build_needed", why)
  q, why = D.qualifies(entry(0, 1), dead)
  check("no builder + pill to place: no discount", q == false and why == "no_builder_build_needed", why)
end
check("no info (old caller): discount kept", D.qualifies(entry(1, 1)) == true)
check("an earlier reason wins (unsafe)", select(2, D.qualifies(
  (function() local e = entry(1, 0); e.safe = false; return e end)(), dead)) == "unsafe")

print("knob off")
C.PT2_DBL_NEED_BUILDER = false
check("knob off: no builder + wall to build: old answer (qualifies)", D.qualifies(entry(1, 0), dead) == true)
check("knob off: no builder + pill to place: old answer (qualifies)", D.qualifies(entry(0, 1), dead) == true)
C.PT2_DBL_NEED_BUILDER = DEFAULT

print("wiring")
check("keel off", C.PRESETS.keel.PT2_DBL_NEED_BUILDER == false)
check("mast off", C.PRESETS.mast.PT2_DBL_NEED_BUILDER == false)
local function src(name)
  local f = io.open(name, "r")
  local s = f and f:read("*a") or ""
  if f then f:close() end
  return s
end
check("goals.lua passes info", src("goals.lua"):find("D.qualifies(de, info)", 1, true) ~= nil)
if HAS_PRINT2 then
  check("goals.lua logs PT2_DBL_NOBUILD", src("goals.lua"):find("PT2_DBL_NOBUILD", 1, true) ~= nil)
end
check("no_blitz passes info", src("pt2_dbl.lua"):find("M.qualifies(e, info)", 1, true) ~= nil)
check("pool_render C_NAMES lists the knob", src("pool_render.lua"):find('"PT2_DBL_NEED_BUILDER",', 1, true) ~= nil)

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
