-- =========================================================================
-- test_haul_flee_near_base.lua -- standalone unit tests (2026-12-14) for
-- C.HAUL_FLEE_NEAR_BASE (haul_avoid.lua M.flee_pick). REFIT g31b0_flee.
-- Debug session 20261214_194648_1_hvm12_g31chew_L part 1, bot0 t=4903:
-- 2 pills aboard, builder dead, armour 15 at (121,133). The haul flee took
-- #12 (112,115) cost 153 over #4 (110,138) cost 117: the #4 route's first
-- square (120,133) is 8.0 from hostile pill #13 (128,133), and the tank
-- stood at 7.0 from it. Then #12 stayed kept on every route-score tie.
--   1. knobs: on by default, off in KEEL and MAST; C_NAMES.
--   2. g31 t=4903: knob off = #12 (the bug); knob on = #4.
--   3. a route that goes nearer to the pill on us still counts it.
--   4. a pill not on our square counts as before.
--   5. tie, current base far dearer: knob off keeps it; knob on switches.
--   6. tie inside REFUEL_BASE_STICK_MARGIN: knob on keeps the current base.
--   7. a better route score still wins over a cheaper base.
--   8. ally tank on the pad (our view): + ALLY_CLAIMED_REFUEL_PENALTY.
--   9. ally slate claims (refuel_at_base / flee_to_base): the pool-1 rule.
--  10. the HAUL_FLEE_NEAR log line, once per change.
-- No engine: a hand-made grass map, stubbed influence / path / LOS.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_haul_flee_near_base.lua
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
local AS     = require("ally_state")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

local LOG = {}
getmetatable(package.loaded["print2"]).__call = function(_, s) LOG[#LOG + 1] = tostring(s) end
local function count_log(pat)
  local n = 0
  for i = 1, #LOG do if LOG[i]:find(pat) then n = n + 1 end end
  return n
end

-- ── Map and stubs ────────────────────────────────────────────────────────
U.ttype = function() return C.T_GRASS end
U.ttype_peek = U.ttype
threat.pill_at = function() return 0 end
PF.wall_hp_between = function() return 0 end
cpf.influence_at = function() return 100 end          -- all our ground
cpf.smart_cost = function(_, sx, sy, dx, dy) return U.mdist(sx, sy, dx, dy) * 10 end

-- Routes: a straight walk from the start, x first then y (the slate trace).
local START = { 121, 133 }
local ROUTE = {}            -- "mx,my" -> explicit flat list, else the walk
local function walk(sx, sy, dx, dy)
  local out = { sx, sy }
  local x, y = sx, sy
  while x ~= dx or y ~= dy do
    if x ~= dx then x = x + (dx > x and 1 or -1) end
    if y ~= dy then y = y + (dy > y and 1 or -1) end
    out[#out + 1] = x; out[#out + 1] = y
  end
  return out
end
cpf.dijkstra_trace_path_by_kind = function(_, dx, dy)
  return ROUTE[dx .. "," .. dy] or walk(START[1], START[2], dx, dy)
end

local HA = G.HA
-- g31 at t=4903: friendly bases #4, #5, #11, #12; pill #13 hostile.
local BASES = {
  [4]  = { owner = "friendly", mx = 110, my = 138 },
  [5]  = { owner = "friendly", mx = 115, my = 140 },
  [11] = { owner = "friendly", mx = 114, my = 110 },
  [12] = { owner = "friendly", mx = 112, my = 115 },
}
local PILLS = { [13] = { owner = "hostile", health = 15, mx = 128, my = 133 } }
local W = { pills = PILLS, bases = BASES }
-- The refuel scorer's scores at t=4903 (REFUEL_CAND).
local function cands(c4, c12)
  return { { id = 4, score = c4 or 117 }, { id = 5, score = 333 },
           { id = 11, score = 168 }, { id = 12, score = c12 or 153 } }
end
-- The #4 route steps west onto (120,133) (8.0 from #13); the #12 route
-- steps north-west onto (120,132) (8.06, out of range).
local function g31_routes()
  ROUTE = {}
  local r4 = { 121, 133, 120, 133 }
  local w = walk(120, 133, 110, 138)
  for i = 3, #w do r4[#r4 + 1] = w[i] end
  ROUTE["110,138"] = r4
  local r12 = { 121, 133, 120, 132 }
  w = walk(120, 132, 112, 115)
  for i = 3, #w do r12[#r12 + 1] = w[i] end
  ROUTE["112,115"] = r12
end
local function mkinfo(mx, my, extra)
  local i = { tankx = mx * 256 + 128, tanky = my * 256 + 128, armour = 15, shells = 15,
              carried_pills = 2, man_status = C.LGM_DEAD, objects = {}, player_number = 0 }
  for k, v in pairs(extra or {}) do i[k] = v end
  return i
end
local tick = 4900
local function mkstate(goal) tick = tick + 3; return { tick = tick, goal = goal } end
local function flee_goal(id)
  local b = BASES[id]
  return { kind = "flee_to_base", mx = b.mx, my = b.my, target_id = id }
end
-- The goals.lua call (cur = the current flee / refuel target).
local function pick(st, info, c, bid, bdist)
  local g = st.goal
  local cmx, cmy
  if g and (g.kind == "flee_to_base" or g.kind == "refuel_at_base") then cmx, cmy = g.mx, g.my end
  bid = bid or 4
  local _, id = HA.flee_pick(st, W, info, START[1], START[2], false, BASES[bid], bid,
                             bdist or 117, c or cands(), cmx, cmy)
  return id
end
C.HAUL_AVOID_COVER = true
C.REFUEL_CARRY_SAFE_BASE = false     -- its own test file
C.HAUL_FLEE_REFUEL_STICKY = true

-- ── 1. knobs ─────────────────────────────────────────────────────────────
print("1. knobs")
do
  local D = dofile((SRC and (SRC .. "/") or "") .. "constants.lua")
  check("HAUL_FLEE_NEAR_BASE default true", D.HAUL_FLEE_NEAR_BASE == true, D.HAUL_FLEE_NEAR_BASE)
  check("keel false", D.PRESETS.keel.HAUL_FLEE_NEAR_BASE == false)
  check("mast false", D.PRESETS.mast.HAUL_FLEE_NEAR_BASE == false)
  local ok = false
  for _, n in ipairs(require("pool_render").C_NAMES) do
    if n == "HAUL_FLEE_NEAR_BASE" then ok = true end
  end
  check("pool_render C_NAMES lists HAUL_FLEE_NEAR_BASE", ok)
end

-- ── 2. g31 t=4903 ────────────────────────────────────────────────────────
print("2. g31 t=4903: (121,133), pill #13 at 7.0, current flee #4")
g31_routes()
do
  C.HAUL_FLEE_NEAR_BASE = false
  local st = mkstate(flee_goal(4))
  check("knob off: #12 (route 0) beats #4 (route 1, the edge square)", pick(st, mkinfo(121, 133)) == 12)
  C.HAUL_FLEE_NEAR_BASE = true
  st = mkstate(flee_goal(4))
  check("knob on: #4 (both route 0, cost 117 < 153)", pick(st, mkinfo(121, 133)) == 4)
  check("  ... note route=0", st._ha_flee_note:find("^ haul_flee{#4 route=0 ") ~= nil, st._ha_flee_note)
  st = mkstate(nil)
  check("knob on, no current goal: #4", pick(st, mkinfo(121, 133)) == 4)
  st = mkstate(flee_goal(12))
  check("knob on, current flee #12: #4 (153 - 117 = 36 > margin 15)", pick(st, mkinfo(121, 133)) == 4)
end

-- ── 3. a route nearer to the pill on us still counts it ─────────────────
print("3. route nearer to the pill on us")
do
  C.HAUL_FLEE_NEAR_BASE = true
  local saved = ROUTE["110,138"]
  -- #4 route now steps east first, onto (122,133) at 6.0 < 7.0.
  local r = { 121, 133, 122, 133 }
  local w = walk(122, 133, 110, 138)
  for i = 3, #w do r[#r + 1] = w[i] end
  ROUTE["110,138"] = r
  local st = mkstate(flee_goal(4))
  check("knob on: #4 route goes nearer = route 1, #12 wins", pick(st, mkinfo(121, 133)) == 12)
  check("  ... note #12 route=0", st._ha_flee_note:find("^ haul_flee{#12 route=0 ") ~= nil, st._ha_flee_note)
  ROUTE["110,138"] = saved
end

-- ── 4. a pill not on our square counts as before ────────────────────────
print("4. pill not on our square")
do
  C.HAUL_FLEE_NEAR_BASE = true
  -- Pill #20 (110,145): 7.0 from the #4 pad, 16.6 from us, far from #12.
  PILLS[20] = { owner = "hostile", health = 15, mx = 110, my = 145 }
  local st = mkstate(flee_goal(4))
  check("knob on: pill #20 not on us covers the #4 route = #12", pick(st, mkinfo(121, 133)) == 12)
  check("  ... note #12 route=0", st._ha_flee_note:find("^ haul_flee{#12 route=0 ") ~= nil, st._ha_flee_note)
  PILLS[20] = nil
end

-- ── 5. tie, current base far dearer ──────────────────────────────────────
-- g31 t=5175: the tank at (110,137), next to #4; both routes clean.
print("5. tie at (110,137), current flee #12")
do
  START = { 110, 137 }; ROUTE = {}
  local c = cands(10, 150)
  C.HAUL_FLEE_NEAR_BASE = false
  local st = mkstate(flee_goal(12))
  check("knob off: keeps #12 on the tie (cost 150 vs 10)", pick(st, mkinfo(110, 137), c, 4, 10) == 12)
  check("  ... note kept", st._ha_flee_note:find(" kept}") ~= nil, st._ha_flee_note)
  C.HAUL_FLEE_NEAR_BASE = true
  st = mkstate(flee_goal(12))
  check("knob on: #4", pick(st, mkinfo(110, 137), c, 4, 10) == 4)
  check("  ... not kept", st._ha_flee_note:find("kept") == nil, st._ha_flee_note)
end

-- ── 6. tie inside the stick margin ──────────────────────────────────────
print("6. tie inside REFUEL_BASE_STICK_MARGIN")
do
  C.HAUL_FLEE_NEAR_BASE = true
  local m = C.REFUEL_BASE_STICK_MARGIN
  check("margin is 15", m == 15, m)
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local st = mkstate(flee_goal(12))
  check("#12 100 vs #4 90: keeps #12", pick(st, mkinfo(110, 137), cands(90, 100), 4, 90) == 12)
  if HAS_PRINT2 then
    check("  ... REFUEL_STICK site=haul_flee", count_log("^REFUEL_STICK t=%d+ site=haul_flee keep=#12 ") == 1, LOG[1])
  end
  check("  ... note kept", st._ha_flee_note:find(" kept}") ~= nil, st._ha_flee_note)
  st = mkstate(flee_goal(12))
  check("#12 100 vs #4 84 (gap 16): #4", pick(st, mkinfo(110, 137), cands(84, 100), 4, 84) == 4)
  C.REFUEL_BASE_STICK_MARGIN = 0
  st = mkstate(flee_goal(12))
  check("margin 0: #12 100 vs #4 99: #4", pick(st, mkinfo(110, 137), cands(99, 100), 4, 99) == 4)
  C.REFUEL_BASE_STICK_MARGIN = m
end

-- ── 7. a better route score still wins ──────────────────────────────────
print("7. route score first")
do
  C.HAUL_FLEE_NEAR_BASE = true
  START = { 121, 133 }; g31_routes()
  PILLS[21] = { owner = "hostile", health = 15, mx = 114, my = 143 }   -- covers #4 and #5 pads
  local st = mkstate(flee_goal(4))
  check("#4 covered by a pill not on us: #12 (route 0) though dearer", pick(st, mkinfo(121, 133)) == 12)
  PILLS[21] = nil
end

-- ── 8. ally tank on the pad ─────────────────────────────────────────────
print("8. ally tank on the pad (our view)")
do
  C.HAUL_FLEE_NEAR_BASE = true
  local ally = { type = 0, info = 0, idnum = 1, x = 110 * 256 + 128, y = 138 * 256 + 128 }
  local st = mkstate(flee_goal(4))
  check("ally on #4: 117 + 100 > 153 = #12", pick(st, mkinfo(121, 133, { objects = { ally } })) == 12)
  local enemy = { type = 0, info = 1, idnum = 2, x = 110 * 256 + 128, y = 138 * 256 + 128 }
  st = mkstate(flee_goal(4))
  check("enemy tank on #4 does not count here: #4", pick(st, mkinfo(121, 133, { objects = { enemy } })) == 4)
  ally.x, ally.y = 112 * 256 + 128, 115 * 256 + 128
  st = mkstate(flee_goal(4))
  check("ally on #12: #4", pick(st, mkinfo(121, 133, { objects = { ally } })) == 4)
  C.HAUL_FLEE_NEAR_BASE = false
  ally.x, ally.y = 110 * 256 + 128, 138 * 256 + 128
  st = mkstate(flee_goal(4))
  check("knob off: the ally on #4 changes nothing (#12 by route)", pick(st, mkinfo(121, 133, { objects = { ally } })) == 12)
  C.HAUL_FLEE_NEAR_BASE = true
end

-- ── 9. ally slate claims ────────────────────────────────────────────────
print("9. ally slate claims")
do
  C.HAUL_FLEE_NEAR_BASE = true
  AS.init()
  local now = tick + 3
  -- We are p2 (low); ally p1 (low) flees to #4: lower number keeps = we pay.
  AS.set_info(1, now, { goal = "flee_to_base", target = "4", low = "1" })
  local st = { tick = now, goal = flee_goal(4) }
  check("p2 vs p1 flee claim on #4, both low: #12",
        pick(st, mkinfo(121, 133, { player_number = 2 })) == 12)
  AS.set_info(1, now, { goal = "refuel_at_base", target = "4", low = "1" })
  st = { tick = now, goal = flee_goal(4) }
  check("p2 vs p1 refuel claim on #4: #12", pick(st, mkinfo(121, 133, { player_number = 2 })) == 12)
  -- We are p0: the lower number keeps it.
  st = { tick = now, goal = flee_goal(4) }
  check("p0 vs p1 claim, both low: p0 keeps #4", pick(st, mkinfo(121, 133, { player_number = 0 })) == 4)
  -- Ally p1 topping off (not low), we are p0 low: we keep it.
  AS.set_info(1, now, { goal = "refuel_at_base", target = "4" })
  st = { tick = now, goal = flee_goal(4) }
  check("p0 low vs p1 not low: #4", pick(st, mkinfo(121, 133, { player_number = 0 })) == 4)
  -- We are p0 not low (armour 40, shells 40), ally p1 low: we pay.
  AS.set_info(1, now, { goal = "refuel_at_base", target = "4", low = "1" })
  st = { tick = now, goal = flee_goal(4) }
  check("p0 not low vs p1 low: #12",
        pick(st, mkinfo(121, 133, { player_number = 0, armour = 40, shells = 40 })) == 12)
  -- Another goal kind does not claim.
  AS.set_info(1, now, { goal = "capture_pill", target = "4", low = "1" })
  st = { tick = now, goal = flee_goal(4) }
  check("ally capture_pill target 4: no claim, #4", pick(st, mkinfo(121, 133, { player_number = 2 })) == 4)
  -- A dead ally's stale slate does not claim.
  AS.set_info(1, now, { goal = "flee_to_base", target = "4", low = "1" })
  st = { tick = now, goal = flee_goal(4), tank_dead_at = { [1] = now + 1 } }
  check("dead ally's claim: #4", pick(st, mkinfo(121, 133, { player_number = 2 })) == 4)
  -- On the pad and claiming: counted once.
  local ally = { type = 0, info = 0, idnum = 1, x = 110 * 256 + 128, y = 138 * 256 + 128 }
  st = { tick = now, goal = flee_goal(4) }
  -- #11 and #12 at 250 / 260: one penalty (217) keeps #4; two (317) would not.
  local c = { { id = 4, score = 117 }, { id = 5, score = 333 },
              { id = 11, score = 260 }, { id = 12, score = 250 } }
  local got = pick(st, mkinfo(121, 133, { player_number = 2, objects = { ally } }), c)
  check("ally p1 on #4 and claiming it: one penalty (217 < 250) = #4", got == 4, got)
  AS.init()
end

-- ── 10. HAUL_FLEE_NEAR log ──────────────────────────────────────────────
print("10. HAUL_FLEE_NEAR log")
do
  C.HAUL_FLEE_NEAR_BASE = true
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local st = mkstate(flee_goal(4))
  pick(st, mkinfo(121, 133))
  if HAS_PRINT2 then
    check("one HAUL_FLEE_NEAR line", count_log("^HAUL_FLEE_NEAR ") == 1, #LOG)
  end
  local l = LOG[#LOG]
  if HAS_PRINT2 then
    check("  ... names pill #13 on us and every base",
          l:find("pick=#4 here_pills=13 cur=#4 bases=%[#11 route=0 cost=168 ally=0; #12 route=0 cost=153 ally=0; "
                 .. "#4 route=0 cost=117 ally=0; #5 route=%d+ cost=333 ally=0%]$") ~= nil, l)
  end
  pick(st, mkinfo(121, 133))
  if HAS_PRINT2 then
    check("same pick: no new line", count_log("^HAUL_FLEE_NEAR ") == 1, #LOG)
  end
  C.HAUL_FLEE_NEAR_BASE = false
  for i = #LOG, 1, -1 do LOG[i] = nil end
  st = mkstate(flee_goal(4))
  pick(st, mkinfo(121, 133))
  check("knob off: no HAUL_FLEE_NEAR line", count_log("^HAUL_FLEE_NEAR ") == 0, LOG[1])
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
