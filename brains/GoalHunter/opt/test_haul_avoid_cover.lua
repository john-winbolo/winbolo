-- =========================================================================
-- test_haul_avoid_cover.lua -- standalone unit tests (2026-12-05) for
-- C.HAUL_AVOID_COVER (haul_avoid.lua, wired in goals.lua): pills aboard and
-- no builder = stay in our influence territory and out of pill fire.
--   1. knobs: on by default, off in KEEL and MAST.
--   2. capture_base under pill cover: rejected at haul level 1.0.
--   3. knob off: allowed.
--   4. level 0 (no pill aboard; builder in tank): allowed.
--   5. refuel_at_base / flee_to_base / take_cover under cover: never rejected.
--   6. territory: a target across the influence border is rejected; a
--      target inside territory is allowed; a route across enemy ground is
--      rejected.
--   7. pool pass: rejected row at the sentinel, refuel row untouched.
--   8. cache pass: tags the row, clears it when the builder is back.
--   9. flee: the safer base beats a cheaper exposed one; the current flee
--      base is kept unless another is strictly better.
--  10. haul_flee_eval still gives level 1.0 through the shared rule.
--  11. explore: a target across the border gives way to a frontier square
--      inside our territory; an inside target is kept; with no frontier
--      square that passes, the tank holds on the safest friendly base.
-- No engine: a hand-made grass map, stubbed influence / path / LOS.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_haul_avoid_cover.lua
-- =========================================================================

local SRC
for _, a in ipairs(arg or {}) do
  local v = a:match("^src=(.+)$")
  if v then SRC = v end
end
package.path = (SRC and (SRC .. "/?.lua;") or "") .. "./?.lua;" .. package.path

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
PF.wall_hp_between = function() return 0 end    -- open ground: every line clear
-- Influence: ours (+100) for x < 120, enemy (-100) for x >= 130, 0 between.
local INF_OVERRIDE = {}
cpf.influence_at = function(x, y)
  local o = INF_OVERRIDE[y * 256 + x]
  if o then return o end
  if x < 120 then return 100 elseif x >= 130 then return -100 end
  return 0
end
local PATHS = {}   -- [dmx*256+dmy] = flat path list, else nil (line fallback)
cpf.dijkstra_trace_path_by_kind = function(_, dx, dy) return PATHS[dx * 256 + dy] end
cpf.smart_cost = function(_, sx, sy, dx, dy) return U.mdist(sx, sy, dx, dy) * 10 end

local HA = G.HA
if not HA then
  check("goals.HA (haul_avoid) exists", false, "nil")
  print(string.format("\n%d passed, %d failed", pass, fail))
  os.exit(1)
end

local TMX, TMY = 100, 100
local function mkinfo(carry, man)
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128, armour = 20, shells = 6,
           carried_pills = carry, man_status = man or C.LGM_DEAD, objects = {} }
end
local tick = 4997
local function mkstate() tick = tick + 1; return { tick = tick, goal = { kind = "none" } } end
-- A hostile pill at (110,100): its fire covers (102..118, 100) on the row.
local function world_with(pills, bases)
  return { pills = pills or {}, bases = bases or {} }
end
local HOT = { [4] = { owner = "hostile", health = 15, mx = 110, my = 100, anger = 1 } }
local function cap(mx, my) return { kind = "capture_base", mx = mx, my = my, target_id = 9 } end

-- ── 1. knobs ─────────────────────────────────────────────────────────────
print("1. knobs")
do
  local D = dofile((SRC and (SRC .. "/") or "") .. "constants.lua")
  check("HAUL_AVOID_COVER default true", D.HAUL_AVOID_COVER == true, D.HAUL_AVOID_COVER)
  check("keel false", D.PRESETS.keel.HAUL_AVOID_COVER == false)
  check("mast false", D.PRESETS.mast.HAUL_AVOID_COVER == false)
end
C.HAUL_AVOID_COVER = true

-- ── 2. capture_base under pill cover, level 1.0 ─────────────────────────
print("2. capture_base under pill cover, builder dead, 2 pills")
do
  local why = HA.goal_why(mkstate(), world_with(HOT), mkinfo(2), cap(112, 100))
  check("rejected", why ~= nil, why)
  check("why names the pill", why and why:find("pill_fire#4") ~= nil, why)
  local why2 = HA.goal_why(mkstate(), world_with(HOT), mkinfo(1, C.LGM_MOVING), cap(112, 100))
  check("builder out (MOVING), 1 pill: rejected", why2 ~= nil, why2)
  -- target outside the fire, route through it (line fallback) is rejected too
  local w = world_with({ [4] = { owner = "neutral", health = 15, mx = 108, my = 108 } })
  local why3 = HA.goal_why(mkstate(), w, mkinfo(2), cap(116, 116))
  check("route through a neutral pill's fire: rejected", why3 and why3:find("route%(line%)") ~= nil, why3)
  local w4 = world_with({ [4] = { owner = "hostile", health = 0, mx = 110, my = 100 } })
  check("dead pill does not count", HA.goal_why(mkstate(), w4, mkinfo(2), cap(112, 100)) == nil)
  local w5 = world_with({ [4] = { owner = "hostile", health = 15, mx = 110, my = 100, in_tank = true } })
  check("pill in a tank does not count", HA.goal_why(mkstate(), w5, mkinfo(2), cap(112, 100)) == nil)
end

-- ── 3. knob off ──────────────────────────────────────────────────────────
print("3. knob off")
do
  C.HAUL_AVOID_COVER = false
  check("allowed", HA.goal_why(mkstate(), world_with(HOT), mkinfo(2), cap(112, 100)) == nil)
  C.HAUL_AVOID_COVER = true
end

-- ── 4. level 0 ───────────────────────────────────────────────────────────
print("4. no haul level 1.0")
do
  check("no pill aboard: allowed",
        HA.goal_why(mkstate(), world_with(HOT), mkinfo(0), cap(112, 100)) == nil)
  check("2 pills, builder in tank: allowed",
        HA.goal_why(mkstate(), world_with(HOT), mkinfo(2, C.LGM_INTANK), cap(112, 100)) == nil)
end

-- ── 5. exempt kinds ──────────────────────────────────────────────────────
print("5. exempt kinds under cover")
for _, k in ipairs({ "refuel_at_base", "flee_to_base", "take_cover", "place_pill_strategic",
                     "rescue_lgm", "attack_pill" }) do
  local g = { kind = k, mx = 112, my = 100, target_id = 1 }
  check(k .. " not rejected", HA.goal_why(mkstate(), world_with(HOT), mkinfo(2), g) == nil)
end

-- ── 6. territory ─────────────────────────────────────────────────────────
print("6. influence territory")
do
  local w = world_with({})
  local why = HA.goal_why(mkstate(), w, mkinfo(2), cap(135, 100))
  check("target across the border (inf<0): rejected",
        why and why:find("enemy_ground") ~= nil, why)
  check("target inside territory: allowed",
        HA.goal_why(mkstate(), w, mkinfo(2), cap(110, 104)) == nil)
  check("target on unclaimed ground (inf 0), no pill fire: allowed",
        HA.goal_why(mkstate(), w, mkinfo(2), cap(125, 100)) == nil)
  -- unclaimed and covered: rejected
  local wc = world_with({ [7] = { owner = "hostile", health = 15, mx = 130, my = 100 } })
  local whyc = HA.goal_why(mkstate(), wc, mkinfo(2), cap(124, 100))
  check("unclaimed + covered (inf 0): rejected", whyc and whyc:find("pill_fire#7") ~= nil, whyc)
  -- a Dijkstra route that dips into enemy ground (target itself ours)
  PATHS[115 * 256 + 90] = { 99, 100, 100, 100, 101, 100, 131, 95, 115, 90 }
  INF_OVERRIDE[95 * 256 + 131] = -100
  local whyr = HA.goal_why(mkstate(), w, mkinfo(2), cap(115, 90))
  check("route across enemy ground (path): rejected",
        whyr and whyr:find("route%(path%) %(131,95%) enemy_ground") ~= nil, whyr)
  PATHS[115 * 256 + 90] = nil
end

-- ── 7. pool pass ─────────────────────────────────────────────────────────
print("7. pool pass")
do
  local pool = {
    { cost = 288, goal = cap(112, 100), desc = "capture_base#9", _pool_idx = 3 },
    { cost = 293, goal = { kind = "refuel_at_base", mx = 112, my = 100, target_id = 2 },
      desc = "refuel", _pool_idx = 1 },
  }
  HA.pool_pass(mkstate(), world_with(HOT), mkinfo(2), pool)
  check("capture_base at the reject sentinel", pool[1].cost >= 1e29, pool[1].cost)
  check("desc carries the why", pool[1].desc:find("REJECT haul_avoid_cover{") ~= nil, pool[1].desc)
  check("refuel untouched", pool[2].cost == 293, pool[2].cost)
  local st = mkstate(); st._order_reject = { kind = "capture_base" }
  local p2 = { { cost = 288, goal = cap(112, 100), _pool_idx = 3 } }
  HA.pool_pass(st, world_with(HOT), mkinfo(2), p2)
  check("chat order active: untouched", p2[1].cost == 288, p2[1].cost)
end

-- ── 8. cache pass ────────────────────────────────────────────────────────
print("8. cache pass")
do
  local st = mkstate()
  st.cost_cache = {
    ["3:9"]  = { _p = 3, _id = 9,  _mx = 112, _my = 100, cost = 288, raw = 288 },
    ["3:10"] = { _p = 3, _id = 10, _mx = 100, _my = 88,  cost = 300 },
    ["1:2"]  = { _p = 1, _id = 2,  _mx = 112, _my = 100, cost = 293 },
    ["4:5"]  = { _p = 4, _id = 5,  _mx = 112, _my = 100, cost = 50, _reject = "stale" },
  }
  -- (100,88): straight north of the tank, 10+ squares from the pill all the way.
  HA.cache_pass(st, world_with(HOT), mkinfo(2))
  local e, e2 = st.cost_cache["3:9"], st.cost_cache["3:10"]
  check("covered row tagged", e._reject == "haul_avoid_cover", e._reject)
  check("why kept on the row", type(e._haul_why) == "string", e._haul_why)
  check("safe row of the same pool untagged", e2._reject == nil, e2._reject)
  check("pool 1 row untouched", st.cost_cache["1:2"]._reject == nil)
  check("another reject kept", st.cost_cache["4:5"]._reject == "stale")
  local PR = require("pool_render")
  local f = PR.get_formula and PR.get_formula(e)
  check("panel text names the rule and the why",
        f and f:find("REJECT haul_avoid_cover") ~= nil and f:find("pill_fire#4", 1, true) ~= nil, f)
  st.tick = st.tick + 1
  HA.cache_pass(st, world_with(HOT), mkinfo(2, C.LGM_INTANK))
  check("builder back: tag cleared", e._reject == nil and e._haul_why == nil, e._reject)
end

-- ── 9. flee base ─────────────────────────────────────────────────────────
print("9. flee base pick")
do
  -- A (106,100): cheap, but the pill at (110,100) covers it.
  -- B (100,85): dearer, clear route on our ground.
  local bases = {
    [1] = { owner = "friendly", mx = 106, my = 100 },
    [2] = { owner = "friendly", mx = 100, my = 85 },
  }
  local w = world_with(HOT, bases)
  local cands = { { id = 1, mx = 106, my = 100, score = 60 } }   -- B: Manhattan early exit
  local st = mkstate()
  local b, id, cost = HA.flee_pick(st, w, mkinfo(2), TMX, TMY, false, bases[1], 1, 60, cands)
  check("safer base picked over the cheaper exposed one", id == 2, id)
  check("cost is its path cost", cost == 150, cost)
  check("note for the pool desc", st._ha_flee_note and st._ha_flee_note:find("haul_flee{#2") ~= nil,
        st._ha_flee_note)
  -- equal route score: lower path cost wins
  local w2 = world_with({}, bases)
  local _, id2 = HA.flee_pick(mkstate(), w2, mkinfo(2), TMX, TMY, false, bases[1], 1, 60, cands)
  check("tie on route: cheaper base", id2 == 1, id2)
  -- stability: fleeing to A already, B only as good -> keep A
  local _, id3 = HA.flee_pick(mkstate(), w2, mkinfo(2), TMX, TMY, false, bases[2], 2, 150,
                              { { id = 2, mx = 100, my = 85, score = 150 } }, 106, 100)
  check("current base kept when the other is not strictly better", id3 == 1, id3)
  -- the current base is exposed: switch to the strictly better one
  local _, id4 = HA.flee_pick(mkstate(), w, mkinfo(2), TMX, TMY, false, bases[1], 1, 60, cands, 106, 100)
  check("current exposed base dropped for a strictly better one", id4 == 2, id4)
  -- enemy-ground squares count in the route score
  local bases3 = {
    [1] = { owner = "friendly", mx = 100, my = 112 },   -- dearer, clean
    [2] = { owner = "friendly", mx = 104, my = 100 },   -- cheap, route via enemy ground
  }
  PATHS[104 * 256 + 100] = { 100, 100, 131, 100, 104, 100 }
  local _, id5 = HA.flee_pick(mkstate(), world_with({}, bases3), mkinfo(2), TMX, TMY, false,
                              bases3[2], 2, 40, { { id = 2, mx = 104, my = 100, score = 40 } })
  check("route on enemy ground loses to a clean dearer one", id5 == 1, id5)
  PATHS[104 * 256 + 100] = nil
end

-- ── 10. shared level rule ───────────────────────────────────────────────
print("10. haul_flee_eval shares the rule")
do
  local st = mkstate(); st.perc = {}
  local h = G.haul_flee_eval(st, mkinfo(1, C.LGM_DEAD), TMX, TMY, world_with({}))
  check("1 pill, builder dead: level 1.0", h.level == 1.0, h.level)
  local h2 = G.haul_flee_eval(st, mkinfo(0, C.LGM_DEAD), TMX, TMY, world_with({}))
  check("no pill: level 0", h2.level == 0, h2.level)
end

-- ── 11. explore under the rule ──────────────────────────────────────────
print("11. explore")
do
  local function frontier(list)   -- heap array; order does not matter here
    local h = { n = #list }
    for i, e in ipairs(list) do h[i] = e[3] * 65536 + e[2] * 256 + e[1] end
    return h
  end
  local function exst(list)
    local st = mkstate(); st.visited = {}; st.frontier = frontier(list); return st
  end
  local function ex(mx, my) return { kind = "explore", mx = mx, my = my } end
  -- across the border: rejected, the inside frontier square is taken
  local st = exst({ { 135, 100, 5 }, { 100, 112, 12 } })
  local g = HA.explore_guard(st, world_with({}), mkinfo(2), ex(135, 100))
  check("explore across the border: replaced", g.kind == "explore" and g.mx == 100 and g.my == 112,
        g.kind .. "@" .. tostring(g.mx) .. "," .. tostring(g.my))
  check("replacement is tagged", g._haul_explore == true)
  -- cheapest passing frontier square wins over a dearer one
  local st2 = exst({ { 100, 120, 20 }, { 135, 100, 5 }, { 100, 112, 12 } })
  local g2 = HA.explore_guard(st2, world_with({}), mkinfo(2), ex(135, 100))
  check("cheapest passing square picked", g2.mx == 100 and g2.my == 112,
        tostring(g2.mx) .. "," .. tostring(g2.my))
  -- inside territory: kept as is
  local gin = ex(100, 112)
  local g3 = HA.explore_guard(exst({}), world_with({}), mkinfo(2), gin)
  check("explore inside territory: allowed", g3 == gin)
  -- covered by a pill: rejected
  local g4 = HA.explore_guard(exst({}), world_with(HOT), mkinfo(2), ex(108, 100))
  check("explore under pill fire: not kept", g4.kind ~= "explore" or g4.mx ~= 108, g4.kind)
  -- rule off (builder in tank): kept
  local gout = ex(135, 100)
  check("builder in tank: explore across the border kept",
        HA.explore_guard(exst({}), world_with({}), mkinfo(2, C.LGM_INTANK), gout) == gout)
  -- no frontier square passes: hold on the safest friendly base
  local bases = {
    [1] = { owner = "friendly", mx = 106, my = 100 },   -- cheap, under the pill
    [2] = { owner = "friendly", mx = 100, my = 85 },    -- dearer, clean
    [3] = { owner = "hostile",  mx = 101, my = 100 },
  }
  local st5 = exst({ { 135, 100, 5 }, { 140, 90, 9 }, { 108, 100, 3 } })
  local g5 = HA.explore_guard(st5, world_with(HOT, bases), mkinfo(2), ex(135, 100))
  check("no passing target: hold on a base", g5.kind == "goto_tile" and g5._haul_hold == true, g5.kind)
  check("hold base = lowest flee route score", g5.target_id == 2 and g5.mx == 100 and g5.my == 85,
        tostring(g5.target_id))
  -- holding already: kept while nothing passes
  st5.goal = g5
  local g6 = HA.explore_guard(st5, world_with(HOT, bases), mkinfo(2), ex(135, 100))
  check("hold kept on the next pick", g6.kind == "goto_tile" and g6.target_id == 2, g6.target_id)
  -- no friendly base at all: stand still
  local g7 = HA.explore_guard(exst({}), world_with({}, {}), mkinfo(2), ex(135, 100))
  check("no friendly base: none (stand still)", g7.kind == "none" and g7._haul_hold == true, g7.kind)
  -- wired into goals.pick_goal: the wrapper calls the guard for explore
  local old_inner = G._pick_goal_inner
  G._pick_goal_inner = function() return ex(135, 100) end
  local g8 = G.pick_goal(exst({ { 100, 112, 12 } }), world_with({}), mkinfo(2), true)
  check("pick_goal applies the guard", g8.mx == 100 and g8.my == 112, tostring(g8.mx))
  C.HAUL_AVOID_COVER = false
  local g9 = G.pick_goal(exst({ { 100, 112, 12 } }), world_with({}), mkinfo(2), true)
  check("knob off: pick_goal explore unchanged", g9.mx == 135, tostring(g9.mx))
  C.HAUL_AVOID_COVER = true
  G._pick_goal_inner = old_inner
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
