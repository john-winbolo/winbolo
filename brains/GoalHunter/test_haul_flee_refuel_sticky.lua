-- =========================================================================
-- test_haul_flee_refuel_sticky.lua -- standalone unit tests (2026-12-06) for
-- C.HAUL_FLEE_REFUEL_STICKY (haul_avoid.lua M.flee_pick, goals.lua flee
-- injection). Debug session 20261206_014555_1_shakedown_bcb bot0
-- t=18300..19181: 1 pill aboard. Builder in tank = refuel_at_base #14 (far,
-- safe pad). A tree repair job sent the builder out = the haul flee picked #15
-- (near, pill-covered pad) by route score. Each builder trip flipped the plan.
--   1. knobs: on by default, off in KEEL and MAST.
--   2. knob off: builder out under refuel_at_base B = flee to A (the bug).
--   3. knob on: the flee keeps B and says "sticky".
--   4. knob on: the flee goal that came from B keeps B on the next replan.
--   5. knob on: a flee goal NOT from a refuel (no _ha_sticky) still re-picks.
--   6. knob on: builder dead = the route-score pick (A).
--   7. replan loop (builder in / out x8): knob off flips the target each
--      replan; knob on never changes the target.
--   8. goals.lua flee injection copies the mark onto the flee goal.
--   9-15 (test pass 2): builder in or dead with the mark; a refuel, flee,
--      flee chain; no current base (no base, nil goal, explore, hostile);
--      knob off; the mark resets per call; the HAUL_FLEE_BASE log; C_NAMES.
-- No engine: a hand-made grass map, stubbed influence / path / LOS.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_haul_flee_refuel_sticky.lua
-- =========================================================================

local SRC
for _, a in ipairs(arg or {}) do
  local v = a:match("^src=(.+)$")
  if v then SRC = v end
end
package.path = (SRC and (SRC .. "/?.lua;") or "") .. "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

if math.atan2 then
  local _a1, _a2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _a1(y) else return _a2(y, x) end end
end
package.loaded["print2"] = setmetatable({ set_tick = function() end }, { __call = function() end })
_G.print2 = _G.print2 or function() end
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 1
_G.OBJECT_NEUTRAL = _G.OBJECT_NEUTRAL or 4

local C      = require("constants")
local U      = require("util")
local threat = require("threat")
local cpf    = require("cpathfinder")
local PF     = require("pathfinder")
local G      = require("goals")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

-- ── Map and stubs ────────────────────────────────────────────────────────
U.ttype = function() return C.T_GRASS end
U.ttype_peek = U.ttype
threat.pill_at = function() return 0 end
PF.wall_hp_between = function() return 0 end
cpf.influence_at = function() return 100 end          -- all our ground
cpf.dijkstra_trace_path_by_kind = function() return nil end   -- line routes
cpf.smart_cost = function(_, sx, sy, dx, dy) return U.mdist(sx, sy, dx, dy) * 10 end

local HA = G.HA
local TMX, TMY = 100, 100
-- A = #15 (106,100): near; pill 1 at (110,100) covers it (route score 1).
-- B = #14 (100,85): far, safe pad; its route passes pills 5 and 6 (score 2).
local BASES = {
  [15] = { owner = "friendly", mx = 106, my = 100 },
  [14] = { owner = "friendly", mx = 100, my = 85 },
}
local PILLS = {
  [1] = { owner = "hostile", health = 15, mx = 110, my = 100 },
  [5] = { owner = "hostile", health = 15, mx = 100, my = 92 },
  [6] = { owner = "hostile", health = 15, mx = 95,  my = 88 },
}
local W = { pills = PILLS, bases = BASES }
local CANDS = { { id = 15, mx = 106, my = 100, score = 60 },
                { id = 14, mx = 100, my = 85,  score = 150 } }
local function mkinfo(man)
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128, armour = 10, shells = 11,
           carried_pills = 1, man_status = man, objects = {} }
end
local tick = 18400
local function mkstate(goal) tick = tick + 50; return { tick = tick, goal = goal } end
local function refuel_goal(id)
  local b = BASES[id]
  return { kind = "refuel_at_base", mx = b.mx, my = b.my, target_id = id }
end
-- The goals.lua call: cur = the current flee_to_base / refuel_at_base target.
local function pick(st, man)
  local g = st.goal
  local cmx, cmy
  if g and (g.kind == "flee_to_base" or g.kind == "refuel_at_base") then cmx, cmy = g.mx, g.my end
  local b, id = HA.flee_pick(st, W, mkinfo(man), TMX, TMY, false, BASES[15], 15, 60, CANDS, cmx, cmy)
  return id, b
end

-- ── 1. knobs ─────────────────────────────────────────────────────────────
print("1. knobs")
do
  local D = dofile((SRC and (SRC .. "/") or "") .. "constants.lua")
  check("HAUL_FLEE_REFUEL_STICKY default true", D.HAUL_FLEE_REFUEL_STICKY == true, D.HAUL_FLEE_REFUEL_STICKY)
  check("keel false", D.PRESETS.keel.HAUL_FLEE_REFUEL_STICKY == false)
  check("mast false", D.PRESETS.mast.HAUL_FLEE_REFUEL_STICKY == false)
end
C.HAUL_AVOID_COVER = true

-- ── 2. knob off: the bug ────────────────────────────────────────────────
print("2. knob off: builder out under refuel_at_base #14")
do
  C.HAUL_FLEE_REFUEL_STICKY = false
  local st = mkstate(refuel_goal(14))
  check("flee re-picks #15 by route score", pick(st, C.LGM_MOVING) == 15)
  check("no sticky mark", st._ha_flee_sticky == nil, st._ha_flee_sticky)
end

-- ── 3. knob on: keep the refuel base ────────────────────────────────────
print("3. knob on: builder out under refuel_at_base #14")
C.HAUL_FLEE_REFUEL_STICKY = true
do
  local st = mkstate(refuel_goal(14))
  check("flee keeps #14", pick(st, C.LGM_MOVING) == 14)
  check("sticky mark set", st._ha_flee_sticky == true, st._ha_flee_sticky)
  check("note says sticky", st._ha_flee_note and st._ha_flee_note:find("sticky") ~= nil, st._ha_flee_note)
  local st2 = mkstate(refuel_goal(15))
  check("refuel #15 kept too (stay on the pad plan)", pick(st2, C.LGM_MOVING) == 15)
end

-- ── 4. flee goal from the refuel keeps the base ─────────────────────────
print("4. knob on: next replan, flee_to_base #14 from the refuel")
do
  local st = mkstate({ kind = "flee_to_base", mx = 100, my = 85, target_id = 14, _ha_sticky = true })
  check("flee keeps #14", pick(st, C.LGM_MOVING) == 14)
  check("sticky mark set again", st._ha_flee_sticky == true)
end

-- ── 5. plain flee goal still re-picks ───────────────────────────────────
print("5. knob on: flee_to_base #14 not from a refuel")
do
  local st = mkstate({ kind = "flee_to_base", mx = 100, my = 85, target_id = 14 })
  check("strictly better #15 wins (old rule)", pick(st, C.LGM_MOVING) == 15)
  check("no sticky mark", st._ha_flee_sticky == nil)
end

-- ── 6. builder dead ─────────────────────────────────────────────────────
print("6. knob on: builder dead")
do
  local st = mkstate(refuel_goal(14))
  check("route-score pick #15", pick(st, C.LGM_DEAD) == 15)
  check("no sticky mark", st._ha_flee_sticky == nil)
end

-- ── 7. replan loop ──────────────────────────────────────────────────────
-- Builder in: the refuel scorer picks #14 (the log: #14 ~398 vs #15 ~812).
-- Builder out: the flee injection (flee_pick) picks; goals.lua copies
-- state._ha_flee_sticky onto the new flee goal. Same kind + target keeps the
-- goal table (init.lua goal change rule).
local function run_loop(knob)
  C.HAUL_FLEE_REFUEL_STICKY = knob
  local st = { tick = 18300, goal = { kind = "flee_to_base", mx = 106, my = 100, target_id = 15 } }
  local targets, changes = {}, 0
  local function set_goal(g)
    local cur = st.goal
    if g.kind ~= cur.kind or g.mx ~= cur.mx or g.my ~= cur.my then
      if g.mx ~= cur.mx or g.my ~= cur.my then changes = changes + 1 end
      st.goal = g
    end
  end
  for i = 1, 8 do
    st.tick = st.tick + 50
    local out = (i % 2 == 0)
    if out then
      st._ha_flee_sticky = nil
      local id, b = pick(st, C.LGM_MOVING)
      set_goal({ kind = "flee_to_base", mx = b.mx, my = b.my, target_id = id,
                 _ha_sticky = st._ha_flee_sticky or nil })
    else
      set_goal(refuel_goal(14))
    end
    targets[#targets + 1] = st.goal.target_id
  end
  return changes, table.concat(targets, ",")
end
print("7. replan loop, builder in / out")
do
  local n_off, seq_off = run_loop(false)
  check("knob off: target flips every replan (" .. seq_off .. ")", n_off >= 7, n_off)
  local n_on, seq_on = run_loop(true)
  check("knob on: one switch to the refuel base, then none (" .. seq_on .. ")", n_on == 1, n_on)
  C.HAUL_FLEE_REFUEL_STICKY = true
end

-- ── 8. goals.lua injection copies the mark ──────────────────────────────
print("8. goals.lua flee injection")
do
  local f = io.open((SRC and (SRC .. "/") or "") .. "goals.lua", "r")
  local s = f and f:read("*a") or ""
  if f then f:close() end
  check("flee goal carries _ha_sticky", s:find("_ha_sticky = state._ha_flee_sticky or nil", 1, true) ~= nil)
  check("mark cleared before the pick", s:find("state._ha_flee_sticky = nil", 1, true) ~= nil)
end

-- ── 9. more cases (2026-12-06, test pass 2) ─────────────────────────────
-- Logs: haul_avoid.lua holds the print2 object; route its calls to LOG.
local LOG = {}
getmetatable(package.loaded["print2"]).__call = function(_, s) LOG[#LOG + 1] = tostring(s) end
local function count_log(pat)
  local n = 0
  for i = 1, #LOG do if LOG[i]:find(pat) then n = n + 1 end end
  return n
end
C.HAUL_FLEE_REFUEL_STICKY = true
print("9. builder in the tank or dead: route-score pick")
do
  local st = mkstate(refuel_goal(14))
  check("refuel #14, builder in: #15", pick(st, C.LGM_INTANK) == 15)
  check("  ... no sticky mark", st._ha_flee_sticky == nil)
  check("  ... note has no sticky", st._ha_flee_note and not st._ha_flee_note:find("sticky"), st._ha_flee_note)
  st = mkstate({ kind = "flee_to_base", mx = 100, my = 85, target_id = 14, _ha_sticky = true })
  check("flee #14 from the refuel, builder in: #15 (the mark needs the builder out)", pick(st, C.LGM_INTANK) == 15)
  st = mkstate({ kind = "flee_to_base", mx = 100, my = 85, target_id = 14, _ha_sticky = true })
  check("flee #14 from the refuel, builder dead: #15", pick(st, C.LGM_DEAD) == 15)
end
print("10. chain refuel -> flee -> flee, then the builder comes back")
do
  local g = refuel_goal(14)
  for i = 1, 4 do
    local st = mkstate(g)
    local id, b = pick(st, C.LGM_MOVING)
    check("step " .. i .. " (" .. g.kind .. "): keeps #14, sticky", id == 14 and st._ha_flee_sticky == true, id)
    g = { kind = "flee_to_base", mx = b.mx, my = b.my, target_id = id, _ha_sticky = st._ha_flee_sticky or nil }
  end
  local st = mkstate(g)
  check("builder back in the tank: #15", pick(st, C.LGM_INTANK) == 15)
end
print("11. no current base")
do
  local st = mkstate({ kind = "refuel_at_base", mx = 50, my = 50, target_id = 99 })
  check("refuel goal on a square with no base, builder out: #15, no sticky",
        pick(st, C.LGM_MOVING) == 15 and st._ha_flee_sticky == nil)
  st = mkstate(nil)
  check("goal nil, builder out: #15, no sticky", pick(st, C.LGM_MOVING) == 15 and st._ha_flee_sticky == nil)
  st = mkstate({ kind = "explore", mx = 100, my = 85 })
  check("explore goal on base #14's square, builder out: #15 (cur only for flee / refuel)",
        pick(st, C.LGM_MOVING) == 15 and st._ha_flee_sticky == nil)
  BASES[14].owner = "hostile"
  st = mkstate(refuel_goal(14))
  check("refuel #14 now hostile, builder out: #15, no sticky",
        pick(st, C.LGM_MOVING) == 15 and st._ha_flee_sticky == nil)
  BASES[14].owner = "friendly"
  -- cur passed, but the goal is not refuel / flee.
  st = mkstate({ kind = "capture_pill", mx = 1, my = 1 })
  local _, id = HA.flee_pick(st, W, mkinfo(C.LGM_MOVING), TMX, TMY, false, BASES[15], 15, 60, CANDS, 100, 85)
  check("cur #14 passed with goal capture_pill, builder out: #15, no sticky",
        id == 15 and st._ha_flee_sticky == nil, id)
end
print("12. knob off")
do
  C.HAUL_FLEE_REFUEL_STICKY = false
  local st = mkstate({ kind = "flee_to_base", mx = 100, my = 85, target_id = 14, _ha_sticky = true })
  check("flee #14 with the mark, builder out: #15", pick(st, C.LGM_MOVING) == 15)
  check("  ... no sticky mark", st._ha_flee_sticky == nil)
  C.HAUL_FLEE_REFUEL_STICKY = true
end
print("13. the mark resets on each call")
do
  local st = mkstate(refuel_goal(14))
  pick(st, C.LGM_MOVING)
  check("first call: sticky", st._ha_flee_sticky == true)
  pick(st, C.LGM_INTANK)
  check("second call, builder in: mark cleared", st._ha_flee_sticky == nil)
end
print("14. HAUL_FLEE_BASE log")
do
  -- Line counts of HAUL_FLEE_BASE alone: C.HAUL_FLEE_NEAR_BASE adds its own
  -- HAUL_FLEE_NEAR line (test_haul_flee_near_base.lua).
  local near_was = C.HAUL_FLEE_NEAR_BASE
  C.HAUL_FLEE_NEAR_BASE = false
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local st = mkstate(refuel_goal(14))
  pick(st, C.LGM_MOVING)
  if HAS_PRINT2 then
    check("sticky pick logs kept=sticky",
          count_log("^HAUL_FLEE_BASE t=%d+ pick=#14@%(100,85%) .* kept=sticky n=2$") == 1, LOG[1])
  end
  pick(st, C.LGM_MOVING); pick(st, C.LGM_MOVING)
  if HAS_PRINT2 then
    check("same pick again: no new line", #LOG == 1, #LOG)
  end
  pick(st, C.LGM_INTANK)
  if HAS_PRINT2 then
    check("builder in: a new line, pick #15, kept=false",
          #LOG == 2 and LOG[2]:find("pick=#15@%(106,100%)") ~= nil and LOG[2]:find("kept=false n=2$") ~= nil, LOG[2])
  end
  pick(st, C.LGM_MOVING)
  if HAS_PRINT2 then
    check("builder out again: a 3rd line, sticky", #LOG == 3 and LOG[3]:find("kept=sticky") ~= nil, LOG[3])
  end
  check("note: haul_flee{#14 ... sticky}",
        st._ha_flee_note:find("^ haul_flee{#14 route=2 enemy=%d+ pills=%d+ sticky}$") ~= nil, st._ha_flee_note)
  local st2 = mkstate(refuel_goal(15))
  pick(st2, C.LGM_MOVING)
  check("refuel #15 (already the best), builder out: sticky mark, note sticky",
        st2._ha_flee_sticky == true and st2._ha_flee_note:find(" sticky}$") ~= nil, st2._ha_flee_note)
  C.HAUL_FLEE_NEAR_BASE = near_was
end
print("15. C_NAMES")
do
  local ok = false
  for _, n in ipairs(require("pool_render").C_NAMES) do
    if n == "HAUL_FLEE_REFUEL_STICKY" then ok = true end
  end
  check("pool_render C_NAMES lists HAUL_FLEE_REFUEL_STICKY", ok)
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
