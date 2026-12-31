-- =========================================================================
-- test_inf_ghost_yield.lua -- standalone unit tests (2026-12-12) for
-- C.INF_GHOST_YIELD (Andrew: "the ghost is invalidated if an enemy places
-- a pill inside it"; arena infghostyld_a):
--   1. knob and presets
--   2. an enemy pill placed inside the ghost area ends the live ghost
--   3. an enemy pill placed between our pill's death and the pickup: no ghost
--   4. enemy pills that stood there while our pill was alive do not count
--   5. an enemy pill outside the stamp area does not count
--   6. knob off: the ghost stays
-- No engine.
--
-- Run from this directory:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_inf_ghost_yield.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local C  = require("constants")
local RV = require("reposition_vote")
local logs = {}
getmetatable(require("print2")).__call = function(_, s) logs[#logs + 1] = s end

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then
    pass = pass + 1
    print(string.format("  ok   %s", name))
  else
    fail = fail + 1
    print(string.format("  FAIL %s   (got %s)", name, tostring(got)))
  end
end

local function pill(mx, my, owner, in_tank, health)
  return { mx = mx, my = my, owner = owner or "friendly", in_tank = in_tank or false,
           health = health or 15 }
end

local function has_log(pat)
  for _, s in ipairs(logs) do if s:find(pat) then return true end end
  return false
end

-- Our pill #2 at (126,123): alive at t=10, dead at t=20, picked up at t=30.
local function setup(extra)
  local st = {}
  local w = { pills = { [2] = pill(126, 123) } }
  for k, v in pairs(extra or {}) do w.pills[k] = v end
  RV.ghost_update(st, w, 10)
  w.pills[2] = pill(126, 123, "friendly", false, 0)
  RV.ghost_update(st, w, 20)
  return st, w
end

-- ── 1. knob ──────────────────────────────────────────────────────────────
print("1. knob and presets")
check("INF_GHOST_YIELD default true", C.INF_GHOST_YIELD == true, C.INF_GHOST_YIELD)
check("PRESETS.mast = false", C.PRESETS.mast.INF_GHOST_YIELD == false, C.PRESETS.mast.INF_GHOST_YIELD)
check("PRESETS.keel = false", C.PRESETS.keel.INF_GHOST_YIELD == false, C.PRESETS.keel.INF_GHOST_YIELD)

-- ── 2. live ghost ends ───────────────────────────────────────────────────
print("2. enemy pill placed inside a live ghost")
do
  local st, w = setup()
  w.pills[2] = pill(126, 123, "friendly", true)
  check("pickup: ghost", RV.ghost_update(st, w, 30) == true and st._inf_ghosts and st._inf_ghosts[2] ~= nil)
  w.pills[10] = pill(126, 123, "hostile")           -- placed on the old tile
  logs = {}
  check("enemy pill: true on the end think", RV.ghost_update(st, w, 31) == true)
  check("  ghost gone", st._inf_ghosts == nil, st._inf_ghosts)
  if HAS_PRINT2 then
    check("  GHOST_YIELD logged", has_log("^GHOST_YIELD t=31 pill#2@%(126,123%) enemy pill#10@%(126,123%) when=live"))
    check("  end why=enemy_pill", has_log("why=enemy_pill"))
  end
  check("  next think: false", RV.ghost_update(st, w, 32) == false)
  -- Edge of the stamp area: d2 = 64 counts.
  st, w = setup()
  w.pills[2] = pill(126, 123, "friendly", true)
  RV.ghost_update(st, w, 30)
  w.pills[11] = pill(126, 131, "hostile")
  RV.ghost_update(st, w, 31)
  check("enemy pill at d2 = 64: ghost gone", st._inf_ghosts == nil, st._inf_ghosts)
  -- A dead enemy pill does not count until it is live.
  st, w = setup()
  w.pills[2] = pill(126, 123, "friendly", true)
  RV.ghost_update(st, w, 30)
  w.pills[12] = pill(127, 124, "hostile", false, 0)
  RV.ghost_update(st, w, 31)
  check("dead enemy pill: ghost stays", st._inf_ghosts ~= nil)
  w.pills[12] = pill(127, 124, "hostile")
  RV.ghost_update(st, w, 32)
  check("  repaired (live): ghost gone", st._inf_ghosts == nil, st._inf_ghosts)
end

-- ── 3. before the pickup ─────────────────────────────────────────────────
print("3. enemy pill placed between the death and the pickup")
do
  local st, w = setup()
  w.pills[10] = pill(125, 122, "hostile")
  RV.ghost_update(st, w, 25)
  w.pills[2] = pill(126, 123, "friendly", true)
  logs = {}
  check("pickup: no ghost", RV.ghost_update(st, w, 30) == false and st._inf_ghosts == nil, st._inf_ghosts)
  if HAS_PRINT2 then
    check("  GHOST_YIELD before_start logged", has_log("^GHOST_YIELD t=30 pill#2@%(126,123%) enemy pill#10@%(125,122%) when=before_start"))
  end
  check("  later thinks: no ghost", RV.ghost_update(st, w, 40) == false)
end

-- ── 4. old enemy pills ───────────────────────────────────────────────────
print("4. enemy pills already there while our pill was alive")
do
  local st, w = setup({ [10] = pill(130, 120, "hostile") })
  w.pills[2] = pill(126, 123, "friendly", true)
  check("pickup: ghost", RV.ghost_update(st, w, 30) == true and st._inf_ghosts ~= nil)
  check("  later think: ghost stays", RV.ghost_update(st, w, 31) == true and st._inf_ghosts ~= nil)
  -- The same enemy pill picked up and placed again inside: counts.
  w.pills[10] = pill(130, 120, "hostile", true)
  RV.ghost_update(st, w, 32)
  check("  enemy carries it: ghost stays", st._inf_ghosts ~= nil)
  w.pills[10] = pill(127, 121, "hostile")
  RV.ghost_update(st, w, 33)
  check("  enemy places it again inside: ghost gone", st._inf_ghosts == nil, st._inf_ghosts)
end

-- ── 5. outside ───────────────────────────────────────────────────────────
print("5. enemy pill outside the stamp area")
do
  local st, w = setup()
  w.pills[2] = pill(126, 123, "friendly", true)
  RV.ghost_update(st, w, 30)
  w.pills[10] = pill(132, 129, "hostile")           -- d2 = 72
  RV.ghost_update(st, w, 31)
  check("d2 = 72: ghost stays", st._inf_ghosts ~= nil)
end

-- ── 6. knob off ──────────────────────────────────────────────────────────
print("6. knob off")
do
  C.INF_GHOST_YIELD = false
  local st, w = setup()
  w.pills[2] = pill(126, 123, "friendly", true)
  RV.ghost_update(st, w, 30)
  w.pills[10] = pill(126, 123, "hostile")
  RV.ghost_update(st, w, 31)
  check("knob off: ghost stays", st._inf_ghosts ~= nil)
  check("  no yield state", st._inf_gh_dead == nil and st._inf_gh_hseen == nil)
  C.INF_GHOST_YIELD = true
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
