-- =========================================================================
-- test_repos_tree_scarce.lua -- standalone unit tests (2026-12-20) for
-- C.REPOS_TREE_SCARCE (Andrew approved the numbers on Dec 20: radius 12,
-- fewer than 2 forest squares, +150). A pill with almost no known forest
-- near it costs REPOS_TREE_SCARCE_PENALTY more to reposition.
--   0. knobs, presets, C_NAMES
--   1. goals.repo_forest_count: circle, brain map (ttype_peek), cache
--   2. position scan: +150 on a scarce pill, none with 2+ forest squares,
--      only eligible pills, the BID row desc
--   3. the penalty can move the pick to a pill with forest near it
--   4. knob off = old behaviour
-- No engine: path costs and roles are stubs.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_repos_tree_scarce.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local C      = require("constants")
C.REPAIR_BOOST, C.REPAIR_SMALL_TOPUP = false, false
local U      = require("util")
local cpf    = require("cpathfinder")
local threat = require("threat")
local PP     = require("pill_portfolio")
local danger = require("danger")
local squad  = require("squad")
local ally_state = require("ally_state")
local G      = require("goals")
local ST     = require("shot_tracker")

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

-- ── Engine stand-ins ─────────────────────────────────────────────────────
cpf.influence_at   = function() return 0 end
cpf.smart_cost_dij_only = function() return 10 end
U.is_placeable     = function() return true end
U.los_coverage     = function() return 0 end
U.ttype            = function() return 4 end
-- The brain's map: FOREST is the set of forest squares (my*256+mx).
local FOREST, PEEKS = {}, 0
U.ttype_peek = function(mx, my)
  PEEKS = PEEKS + 1
  return FOREST[my * 256 + mx] and C.T_FOREST or 4
end
threat.at          = function() return 0 end
threat.coverage_at = function() return 0 end
threat.pill_at     = function() return 0 end
danger.should_panic_build = function() return false, 0, "test" end
danger.tank_fire_age = function() return nil, nil end
squad.blitz_shot_lines = function() return nil end
_G.cpf_dijkstra_lookup_by_kind = function() return 20 end
_G.cpf_estimate_tank_travel_ticks = function() return 50 end
_G.KIND_NORMAL = 0
ally_state.init()
C.FOCUS_SPIKE_ENABLED = false
PP.role_of = function(p) return p._role or "back" end
for i = #ST.shots, 1, -1 do ST.shots[i] = nil end

local LOG = {}
_G.BRAIN_DEBUG_MODE = true
_G.BRAIN_POOL_VIZ = true
getmetatable(require("print2")).__call = function(_, s) LOG[#LOG + 1] = tostring(s) end
local function logged(pat)
  for _, l in ipairs(LOG) do if l:find(pat) then return l end end
  return nil
end

local NOW = 50000
local function forest(list)
  FOREST = {}
  for _, t in ipairs(list) do FOREST[t[2] * 256 + t[1]] = true end
end
local function pill(mx, my, role)
  return { mx = mx, my = my, owner = "friendly", health = 15, in_tank = false, _role = role }
end
-- Pills 11 (135,114) and 3 (111,100): back. Pill 9 (150,150): aggro.
local function world()
  return { tick = NOW, pills = { [11] = pill(135, 114), [3] = pill(111, 100), [9] = pill(150, 150, "aggro") },
           bases = {} }
end
local function info()
  return { player_number = 0, man_status = C.LGM_INTANK, inboat = false,
           shells = 40, carried_pills = 0, players = {}, trees = 8,
           tankx = 130 * 256 + 128, tanky = 115 * 256 + 128, armour = 40,
           allies = 0, player_bots = 0, objects = {} }
end
local eval_repo = G._POOL_EVALUATORS[10]
local function scan(st)
  st = st or { tick = NOW, perc = { enemy_tanks = {} }, phase = "mid",
               goal = { kind = "attack_base", mx = 130, my = 115, target_id = 4 } }
  local inf = info()
  eval_repo(st, world(), inf, 130, 115, false, inf.shells, true)   -- score_only
  local by = {}
  for _, c in ipairs(st._repo_score.cands) do by[c.pid] = c end
  return st, by
end
local function row(st)
  local inf = info()
  return eval_repo(st, world(), inf, 130, 115, false, inf.shells, false)
end

-- ── 0. knobs ─────────────────────────────────────────────────────────────
print("0. knobs, presets, C_NAMES")
check("REPOS_TREE_SCARCE default true", C.REPOS_TREE_SCARCE == true, C.REPOS_TREE_SCARCE)
check("RADIUS = 12", C.REPOS_TREE_SCARCE_RADIUS == 12, C.REPOS_TREE_SCARCE_RADIUS)
check("MIN_FOREST = 2", C.REPOS_TREE_SCARCE_MIN_FOREST == 2, C.REPOS_TREE_SCARCE_MIN_FOREST)
check("PENALTY = 150", C.REPOS_TREE_SCARCE_PENALTY == 150, C.REPOS_TREE_SCARCE_PENALTY)
check("PRESETS.keel = false", C.PRESETS.keel.REPOS_TREE_SCARCE == false, C.PRESETS.keel.REPOS_TREE_SCARCE)
check("PRESETS.mast = false", C.PRESETS.mast.REPOS_TREE_SCARCE == false, C.PRESETS.mast.REPOS_TREE_SCARCE)
do
  local seen = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do seen[n] = true end
  for _, n in ipairs({ "REPOS_TREE_SCARCE", "REPOS_TREE_SCARCE_RADIUS", "REPOS_TREE_SCARCE_MIN_FOREST",
                       "REPOS_TREE_SCARCE_PENALTY" }) do
    check("C_NAMES has " .. n, seen[n])
  end
end

-- ── 1. repo_forest_count ─────────────────────────────────────────────────
print("1. goals.repo_forest_count")
do
  -- (147,114) is 12 away (in), (148,114) 13 (out), (144,122) 9^2+8^2=145>144 (out),
  -- (143,121) 8^2+7^2=113 (in).
  forest({ { 147, 114 }, { 148, 114 }, { 144, 122 }, { 143, 121 } })
  local st = { tick = NOW }
  check("circle radius 12: 2 in, 2 out", G.repo_forest_count(st, 135, 114) == 2,
        G.repo_forest_count({ tick = NOW }, 135, 114))
  PEEKS = 0
  forest({})
  check("cached: same count, no map reads", G.repo_forest_count(st, 135, 114) == 2 and PEEKS == 0, PEEKS)
  st.tick = NOW + 500
  check("cache ends after 500 ticks", G.repo_forest_count(st, 135, 114) == 0, "")
  forest({ { 0, 0 }, { 1, 1 } })
  check("map edge: no read outside 0..255", G.repo_forest_count({ tick = NOW }, 0, 0) == 2, "")
end

-- ── 2. position scan ─────────────────────────────────────────────────────
print("2. position scan")
do
  LOG = {}
  forest({})   -- no forest anywhere
  local _, by = scan()
  local st2, by2
  forest({ { 135, 110 }, { 136, 110 }, { 111, 104 }, { 112, 104 } })   -- 2 near pill 11, 2 near pill 3
  st2, by2 = scan()
  check("no forest: pill 11 scarce, +150", by[11].scarce_pen == 150 and by[11].scarce_n == 0, by[11].scarce_pen)
  check("  score is 150 more than with forest", by[11].pos - by2[11].pos == 150, by[11].pos - by2[11].pos)
  check("2 forest squares: no penalty", by2[11].scarce_pen == nil and by2[11].scarce_n == 2, by2[11].scarce_n)
  check("aggro pill 9 (not eligible): not counted", by[9].scarce_n == nil and by[9].scarce_pen == nil, by[9].scarce_n)
  if HAS_PRINT2 then
    check("REPOS_TREE_SCARCE logged with count, radius, before, after",
          logged("REPOS_TREE_SCARCE t=%d+ pill#11 @%(135,114%) forest=0<2 r=12 score %-?%d+ %-> %-?%d+"), LOG[1])
    local l = logged("REPOS_TREE_SCARCE t=%d+ pill#11 ") or ""
    local a, b = l:match("score (%-?%d+) %-> (%-?%d+)")
    check("  after = before + 150", a and tonumber(b) - tonumber(a) == 150, l)
  end
  forest({ { 135, 110 } })   -- 1 forest square: still scarce
  local _, by3 = scan()
  check("1 forest square: scarce", by3[11].scarce_pen == 150 and by3[11].scarce_n == 1, by3[11].scarce_n)
  -- the BID row shows it
  forest({})
  local st = scan()
  local r = row(st)
  check("BID row desc shows +scarce150(forest 0<2 r12)",
        r and (r.desc or ""):find("+scarce150(forest 0<2 r12 REPOS_TREE_SCARCE)", 1, true) ~= nil, r and r.desc)
end

-- ── 3. the pick moves ────────────────────────────────────────────────────
print("3. the penalty changes the pick")
do
  -- Pill 11 is nearer the tank (130,115) than pill 3: it wins on travel.
  forest({ { 111, 104 }, { 112, 104 } })   -- forest only near pill 3
  local st, by = scan()
  check("pill 11 scarce, pill 3 not", by[11].scarce_pen == 150 and by[3].scarce_pen == nil, "")
  local r = row(st)
  forest({})
  C.REPOS_TREE_SCARCE = false
  local st0 = scan()
  local r0 = row(st0)
  C.REPOS_TREE_SCARCE = true
  check("knob off: pick pill 11", r0 and r0.goal.target_id == 11, r0 and r0.goal.target_id)
  check("knob on: pick moves to pill 3 (forest near it)", r and r.goal.target_id == 3, r and r.goal.target_id)
end

-- ── 4. knob off ──────────────────────────────────────────────────────────
print("4. knob off = old behaviour")
do
  C.REPOS_TREE_SCARCE = false
  forest({})
  PEEKS = 0
  local _, by = scan()
  check("no penalty", by[11].scarce_pen == nil and by[11].scarce_n == nil, by[11].scarce_pen)
  check("no map reads", PEEKS == 0, PEEKS)
  C.REPOS_TREE_SCARCE = true
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
