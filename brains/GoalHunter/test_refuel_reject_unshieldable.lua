-- =========================================================================
-- test_refuel_reject_unshieldable.lua -- standalone unit tests (2026-12-11)
-- for C.REFUEL_REJECT_UNSHIELDABLE (constants.lua, goals.lua
-- M.refuel_unshieldable / refuel_shield_spot, refuel_fire_fallback.lua
-- on_pad, builder.lua base_shield_pick side square).
--
-- Andrew: "With no builder, unless there are natural blockers, it should
-- reject refuel on such a base." / "if we know we can't use blockers let's
-- reject that base" / "water should get road then blockers" / "an enemy
-- pillbox or enemy base is unpassable". Old rule: the tank drove to a pad a
-- pill reaches, aborted there (REFUEL_FIRE_ABORT why=builder_dead /
-- no_wood / no_wall_spot), blocked the pad 200 ticks, and drove back.
--
-- Tank at (146,121). Base #1 at (140,121), 6 tiles: the cheap one. Base #2
-- at (156,121), 10 tiles. Pill #14 at (140,126), 5 tiles south of #1: in
-- reach of the pad, not beside it (REFUEL_PADHIT_REJECT does not fire). Its
-- blocker squares are (139..141,122). Path cost 10 per Manhattan tile; the
-- threat grids read 0. Both refuel paths (pool 1 and eval_refuel).
-- Reasons: builder_dead, no_wall_spot (deep sea / pill / base squares),
-- no_wood (trees short, no forest; a river spot costs the road too).
-- Not rejected: a wall or half wall in the shell line, builder alive with a
-- land spot and trees, river-only spots with trees for road + wall.
--
-- Run from this directory with the LuaJIT built beside the game:
--   /d/Development/winbolo-combined/build/_deps/luajit_src-src/src/luajit.exe test_refuel_reject_unshieldable.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, ...)
    local t = {}
    for i = 1, select("#", ...) do t[#t + 1] = tostring((select(i, ...))) end
    LOG[#LOG + 1] = table.concat(t)
  end })

_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
local TMX, TMY = 146, 121
_G.cpf_dijkstra_lookup_by_kind = function(kind, x, y)
  return (math.abs(x - TMX) + math.abs(y - TMY)) * 10
end
_G.cpf_dijkstra_trace_path_by_kind = function() return nil end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.cpf_cost_to = _G.cpf_cost_to or function() return 1e30 end
_G.cpf_set_config = _G.cpf_set_config or function() end
_G.cpf_dijkstra_next_step = _G.cpf_dijkstra_next_step or function() return nil end
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
-- Grass everywhere, except the squares in WALLS (terrain code).
local WALLS = {}
_G.get_terrain = function(x, y) return WALLS[y * 256 + x] or 7 end

local C = require("constants")
local U = require("util")
local G = require("goals")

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
local function log_has(pat)
  for i = 1, #LOG do if LOG[i]:find(pat) then return LOG[i] end end
  return nil
end

local function mkworld(opts)
  opts = opts or {}
  local w = { tanks = {}, pills = {}, bases = {
    [1] = { mx = 140, my = 121, owner = "friendly", health = 90,
            armour = 90, shells = 40, last_seen = 50150 },
    [2] = { mx = 156, my = 121, owner = "friendly", health = 90,
            armour = 90, shells = 40, last_seen = 50150 },
  } }
  w.pills[14] = { mx = opts.pmx or 140, my = opts.pmy or 126,
                  owner = opts.pill_owner or "hostile", health = 8 }
  if opts.base3 then
    w.bases[3] = { mx = opts.base3[1], my = opts.base3[2], owner = "hostile", health = 90,
                   armour = 90, shells = 40, last_seen = 50150 }
  end
  for id, q in pairs(opts.pills or {}) do w.pills[id] = q end
  if opts.hit2 then
    w.pills[15] = { mx = 156, my = 126, owner = "neutral", health = 5 }
  end
  return w
end
local function mkstate(extra)
  local s = { tick = 50153, cost_cache = {}, armour_target = 40, shell_target = 40,
    goal = { kind = "none" },
    perc = { friendly_pills_damaged = 0, attackable_pill_count = 0,
             neutral_base_count = 0,
             hostile_base_count = 0, friendly_base_count = 2, enemy_tanks = {},
             dead_neutral_pill_count = 0, threat_at_tank = 0 } }
  for k, v in pairs(extra or {}) do s[k] = v end
  return s
end
local TREES = 5
local function mkinfo(man)
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128,
    man_status = man or C.LGM_DEAD,
    trees = TREES, shells = 35, mines = 0, armour = 10, player_number = 0 }
end

local function run_finalize(world, man, extra)
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local state, info = mkstate(extra), mkinfo(man)
  local ok, err = pcall(G.build_eval_queue, state, world, info)
  if ok then
    for _ = 1, 400 do
      ok, err = pcall(G.step_eval_queue, state, world, info)
      if not ok then break end
    end
  end
  if ok then ok, err = pcall(G.finalize_pools, state, world, info) end
  if not ok then return nil, err end
  return state
end
local function run_eval(world, man, extra)
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local state, info = mkstate(extra), mkinfo(man)
  local ok, err = pcall(G.fill_pool_cache, state, world, info)
  if not ok then return nil, err end
  return state
end
local function pick(state)
  local pc1 = state and state.pool_cache and state.pool_cache[1]
  return pc1 and pc1.goal and pc1.goal.target_id or nil
end

print("knobs")
check("REFUEL_REJECT_UNSHIELDABLE default true", C.REFUEL_REJECT_UNSHIELDABLE == true)
check("mast preset false", C.PRESETS.mast.REFUEL_REJECT_UNSHIELDABLE == false)
check("keel preset false", C.PRESETS.keel.REFUEL_REJECT_UNSHIELDABLE == false)
for _, k in ipairs({ "keel_focus", "keel_focus_raw", "keel_focus_loose", "keel_focus_bench" }) do
  if C.PRESETS[k] then
    check(k .. " preset false", C.PRESETS[k].REFUEL_REJECT_UNSHIELDABLE == false)
  end
end

local KNOB = C.REFUEL_REJECT_UNSHIELDABLE
for _, path in ipairs({ { "pool1", run_finalize }, { "eval_refuel", run_eval } }) do
  local pname, run = path[1], path[2]
  print(pname)
  WALLS = {}

  -- 1. Dead builder, pad in reach, clear line -> #1 rejected, #2 picked.
  local st, err = run(mkworld())
  check(pname .. " dead + reach: runs", st ~= nil, err)
  check(pname .. " dead + reach: base #2 picked", pick(st) == 2, pick(st))
  if pname == "pool1" then
    local ce = st and st.cost_cache["1:1"]
    check(pname .. " #1 row _reject unshieldable{builder_dead: #14 ...}",
          ce and tostring(ce._reject):find("^unshieldable{builder_dead: #14 at 5%.0 <= 8%.71, clear line}$") ~= nil,
          ce and ce._reject)
    check(pname .. " #1 row cost INF", ce and ce.cost >= 1e29, ce and ce.cost)
  else
    if HAS_PRINT2 then
      check(pname .. " REFUEL_CAND REJECT line for #1",
            log_has("^REFUEL_CAND base#1 @%(140,121%) REJECT unshieldable{builder_dead: #14") ~= nil, LOG[1])
    end
  end

  -- 2. A wall standing in the shell line (natural blocker) -> #1 picked.
  WALLS = { [124 * 256 + 140] = C.T_BUILDING }
  st, err = run(mkworld())
  check(pname .. " dead + wall in line: #1 picked", pick(st) == 1, pick(st) or err)
  WALLS = { [123 * 256 + 140] = C.T_HALFBUILD }
  st = run(mkworld())
  check(pname .. " dead + half wall in line: #1 picked", pick(st) == 1, pick(st))
  -- A wall off the line does not block.
  WALLS = { [124 * 256 + 142] = C.T_BUILDING }
  st = run(mkworld())
  check(pname .. " dead + wall off the line: #2 picked", pick(st) == 2, pick(st))
  WALLS = {}

  -- 3. Builder in the tank, or out working -> #1 picked.
  st = run(mkworld(), C.LGM_INTANK)
  check(pname .. " builder in tank: #1 picked", pick(st) == 1, pick(st))
  st = run(mkworld(), C.LGM_MOVING)
  check(pname .. " builder out: #1 picked", pick(st) == 1, pick(st))

  -- 4. Knob off -> the old pick.
  C.REFUEL_REJECT_UNSHIELDABLE = false
  st = run(mkworld())
  check(pname .. " knob off: #1 picked (old pick)", pick(st) == 1, pick(st))
  check(pname .. " knob off: no exposed_nobuilder line", not log_has("unshieldable"),
        log_has("unshieldable"))
  C.REFUEL_REJECT_UNSHIELDABLE = KNOB

  -- 5. Out of reach (9 tiles), friendly pill -> #1 picked.
  st = run(mkworld({ pmy = 130 }))
  check(pname .. " pill 9 tiles off: #1 picked", pick(st) == 1, pick(st))
  st = run(mkworld({ pill_owner = "friendly" }))
  check(pname .. " friendly pill: #1 picked", pick(st) == 1, pick(st))
  st = run(mkworld({ pill_owner = "neutral" }))
  check(pname .. " neutral pill: #2 picked", pick(st) == 2, pick(st))

  -- 6. A hit mark on #1 (wall in line) rejects it while the builder is dead.
  WALLS = { [124 * 256 + 140] = C.T_BUILDING }
  st = run(mkworld(), C.LGM_DEAD, { _rexnb_hit = { [U.mkey(140, 121)] = 14 } })
  check(pname .. " hit mark + wall: #2 picked", pick(st) == 2, pick(st))
  st = run(mkworld(), C.LGM_INTANK, { _rexnb_hit = { [U.mkey(140, 121)] = 14 } })
  check(pname .. " hit mark, builder back: #1 picked", pick(st) == 1, pick(st))
  check(pname .. " hit mark cleared when the builder is back", st and st._rexnb_hit == nil,
        st and st._rexnb_hit)
  WALLS = {}

  -- 7. Every base exposed: no refuel pick (as any other refuel reject).
  st, err = run(mkworld({ hit2 = true }))
  check(pname .. " all exposed: runs", st ~= nil, err)
  check(pname .. " all exposed: no refuel pick", st and pick(st) == nil, pick(st))

  -- 9. no_wall_spot (builder in the tank, trees 5): every blocker square
  --    of pill #14 is one no wall can go on.
  local IN = C.LGM_INTANK
  local function sq(x, y) return y * 256 + x end
  WALLS = { [sq(139, 122)] = C.T_DEEPSEA, [sq(140, 122)] = C.T_DEEPSEA, [sq(141, 122)] = C.T_DEEPSEA }
  st = run(mkworld(), IN)
  check(pname .. " all deep sea: #2 picked", pick(st) == 2, pick(st))
  if pname == "pool1" then
    local ce = st and st.cost_cache["1:1"]
    check(pname .. " all deep sea: tag no_wall_spot",
          ce and tostring(ce._reject):find("^unshieldable{no_wall_spot: #14") ~= nil, ce and ce._reject)
  else
    if HAS_PRINT2 then
      check(pname .. " all deep sea: REJECT line", log_has("REJECT unshieldable{no_wall_spot: #14") ~= nil, LOG[1])
    end
  end
  -- deep sea + enemy base + enemy pill (health 0, still on its square)
  WALLS = { [sq(139, 122)] = C.T_DEEPSEA }
  st = run(mkworld({ base3 = { 140, 122 },
                     pills = { [30] = { mx = 141, my = 122, owner = "hostile", health = 0 } } }), IN)
  check(pname .. " deep sea + enemy base + enemy pill: #2 picked", pick(st) == 2, pick(st))
  -- the same with a live enemy pill on (141,122)
  st = run(mkworld({ base3 = { 140, 122 },
                     pills = { [30] = { mx = 141, my = 122, owner = "hostile", health = 8 } } }), IN)
  check(pname .. " deep sea + enemy base + live enemy pill: #2 picked", pick(st) == 2, pick(st))
  -- one land square left -> not rejected
  WALLS = { [sq(139, 122)] = C.T_DEEPSEA, [sq(140, 122)] = C.T_BOAT }
  st = run(mkworld(), IN)
  check(pname .. " deep sea + boat + one grass square: #1 picked", pick(st) == 1, pick(st))

  -- 10. River only: road then wall, 4 trees.
  WALLS = { [sq(139, 122)] = C.T_RIVER, [sq(140, 122)] = C.T_RIVER, [sq(141, 122)] = C.T_RIVER }
  st = run(mkworld(), IN)
  check(pname .. " river only, 5 trees: #1 picked", pick(st) == 1, pick(st))
  TREES = 4
  st = run(mkworld(), IN)
  check(pname .. " river only, 4 trees: #1 picked", pick(st) == 1, pick(st))
  TREES = 3
  st = run(mkworld(), IN)
  check(pname .. " river only, 3 trees, no forest: #2 picked", pick(st) == 2, pick(st))
  if pname == "pool1" then
    local ce = st and st.cost_cache["1:1"]
    check(pname .. " river only, 3 trees: tag no_wood need=4",
          ce and tostring(ce._reject):find("^unshieldable{no_wood: trees=3 need=4 %(walls=1 river_roads=1%) forests=0}$") ~= nil,
          ce and ce._reject)
  end
  -- 10b. River only, 5 trees, C.BSV2_WATER_WALL off: the planner takes no
  -- river square, so neither does the pick (one square rule): no_wall_spot.
  TREES = 5
  C.BSV2_WATER_WALL = false
  st = run(mkworld(), IN)
  check(pname .. " river only, water walls off: #2 picked", pick(st) == 2, pick(st))
  C.BSV2_WATER_WALL = true
  -- 11. no_wood on land: need 2.
  WALLS = {}
  TREES = 1
  st = run(mkworld(), IN)
  check(pname .. " land spot, 1 tree, no forest: #2 picked", pick(st) == 2, pick(st))
  -- a forest within reach of the pad: not rejected
  WALLS = { [sq(137, 119)] = C.T_FOREST }
  st = run(mkworld(), IN)
  check(pname .. " land spot, 1 tree, forest near: #1 picked", pick(st) == 1, pick(st))
  TREES = 2
  WALLS = {}
  st = run(mkworld(), IN)
  check(pname .. " land spot, 2 trees: #1 picked", pick(st) == 1, pick(st))
  -- knob off: the old pick
  C.REFUEL_REJECT_UNSHIELDABLE = false
  TREES = 0
  WALLS = { [sq(139, 122)] = C.T_DEEPSEA, [sq(140, 122)] = C.T_DEEPSEA, [sq(141, 122)] = C.T_DEEPSEA }
  st = run(mkworld(), IN)
  check(pname .. " knob off, no spot, 0 trees: #1 picked", pick(st) == 1, pick(st))
  C.REFUEL_REJECT_UNSHIELDABLE = KNOB
  TREES = 5
  WALLS = {}
end

-- 8. On the pad (refuel_fire_fallback.lua). The base shield would still
--    plan a wall (a pad the line test calls blocked can still be partly
--    open to the exact shell sim), so the old arrival check aborted with
--    why=builder_dead.
print("on the pad")
do
  _G.BRAIN_DEBUG_MODE = true
  local RFF = require("refuel_fire_fallback")
  local B = require("builder")
  local A = require("attack")
  local old_pick, old_clear = B.base_shield_pick, A.clear_attack_goal
  B.base_shield_pick = function(state, tmx, tmy, world)
    local p = world.pills[14]
    return p, 5, 140, 122, { { mx = 140, my = 122 } }, nil
  end
  A.clear_attack_goal = function(state) state.goal = { kind = "none" } end
  C.REFUEL_FIRE_FALLBACK = true
  C.REFUEL_PAD_PARK = false

  local function pad(man)
    for i = #LOG, 1, -1 do LOG[i] = nil end
    local state = { tick = 5000, builder = { mode = "idle" }, took_damage_this_tick = false,
      perc = { pill_threats = {} },
      goal = { kind = "refuel_at_base", mx = 140, my = 121, target_id = 1 } }
    local info = { tankx = 140 * 256 + 128, tanky = 121 * 256 + 128, armour = 25, trees = 4,
      man_status = man }
    return state, mkworld(), info
  end

  -- 8a. Knob on, dead, wall in line: arrival does not abort.
  WALLS = { [124 * 256 + 140] = C.T_BUILDING }
  local state, world, info = pad(C.LGM_DEAD)
  RFF.tick(state, world, info, 5000)
  check("8a: arrival with a natural blocker: goal kept", state.goal.kind == "refuel_at_base", state.goal.kind)
  if HAS_PRINT2 then
    check("8a: REFUEL_FIRE_NOBUILDER_OK logged", log_has("^REFUEL_FIRE_NOBUILDER_OK t=5000 base#1") ~= nil, LOG[1])
  end
  -- 8b. Then a hit: abort, and the pad is marked for the pick.
  state.took_damage_this_tick = true
  RFF.tick(state, world, info, 5010)
  if HAS_PRINT2 then
    check("8b: hit aborts builder_dead", log_has("REFUEL_FIRE_ABORT.*why=builder_dead") ~= nil, LOG[#LOG])
  end
  check("8b: knob on: the pad is blocked 30 s (REFUEL_UNUSABLE_BLOCK_TICKS)",
        state.blocked and state.blocked[U.mkey(140, 121)] == 5010 + C.REFUEL_UNUSABLE_BLOCK_TICKS
          and C.REFUEL_UNUSABLE_BLOCK_TICKS == 1500,
        state.blocked and state.blocked[U.mkey(140, 121)])
  if HAS_PRINT2 then
    check("8b: abort log says block 1500", log_has("REFUEL_FIRE_ABORT.*%-> block 1500, replan") ~= nil, LOG[#LOG])
  end
  check("8b: pad marked", state._rexnb_hit and state._rexnb_hit[U.mkey(140, 121)] == 14,
        state._rexnb_hit and state._rexnb_hit[U.mkey(140, 121)])
  local ex, id = G.refuel_unshieldable(state, world, info, 140, 121)
  check("8b: the pick rejects the marked pad", ex == true and id == 14, tostring(ex) .. "/" .. tostring(id))

  -- 8c. Knob off, same pad: the old arrival abort.
  C.REFUEL_REJECT_UNSHIELDABLE = false
  state, world, info = pad(C.LGM_DEAD)
  RFF.tick(state, world, info, 5000)
  if HAS_PRINT2 then
    check("8c: knob off: arrival aborts builder_dead",
          log_has("REFUEL_FIRE_ABORT.*trig=reach#14.*why=builder_dead") ~= nil, LOG[1])
  end
  check("8c: knob off: the old 200-tick block",
        state.blocked and state.blocked[U.mkey(140, 121)] == 5000 + RFF.BLOCK_TICKS and RFF.BLOCK_TICKS == 200,
        state.blocked and state.blocked[U.mkey(140, 121)])
  C.REFUEL_REJECT_UNSHIELDABLE = KNOB

  -- 8d. Knob on, dead, clear line: the arrival abort stays.
  WALLS = {}
  state, world, info = pad(C.LGM_DEAD)
  RFF.tick(state, world, info, 5000)
  if HAS_PRINT2 then
    check("8d: clear line: arrival aborts builder_dead",
          log_has("REFUEL_FIRE_ABORT.*trig=reach#14.*why=builder_dead") ~= nil, LOG[1])
  end
  check("8d: arrival abort: blocked 1500",
        state.blocked and state.blocked[U.mkey(140, 121)] == 5000 + 1500,
        state.blocked and state.blocked[U.mkey(140, 121)])

  -- 8e. Knob on, builder alive, no wall spot (sea on the pill side) and a
  -- hit: abort no_wall_spot, blocked 1500 (every give-up reason is unusable).
  WALLS = { [121 * 256 + 139] = C.T_DEEPSEA, [122 * 256 + 139] = C.T_DEEPSEA,
            [122 * 256 + 140] = C.T_DEEPSEA, [122 * 256 + 141] = C.T_DEEPSEA,
            [121 * 256 + 141] = C.T_DEEPSEA }
  local stub_pick = B.base_shield_pick
  B.base_shield_pick = function() return nil end  -- the planner finds no wall square
  state, world, info = pad(C.LGM_INTANK)
  state.took_damage_this_tick = true
  RFF.tick(state, world, info, 5000)
  local ab = log_has("REFUEL_FIRE_ABORT.*why=no_wall_spot")
  if HAS_PRINT2 then
    check("8e: live builder, no spot: abort with a block of 1500",
          ab ~= nil and state.blocked and state.blocked[U.mkey(140, 121)] == 6500,
          tostring(LOG[#LOG]))
  end
  B.base_shield_pick = stub_pick
  WALLS = {}

  B.base_shield_pick, A.clear_attack_goal = old_pick, old_clear
end


-- 12. The spot rule by geometry (no map change).
print("spot geometry")
do
  WALLS = {}
  local w = { pills = {}, bases = {} }
  check("12: pill straight beside: no spot", G.refuel_shield_spot(w, 141, 121, 140, 121) == nil)
  local k, x, y = G.refuel_shield_spot(w, 141, 122, 140, 121)
  check("12: pill on a ring corner: side square", k == "land" and x == 141 and y == 121, tostring(k) .. x .. "," .. y)
  k, x, y = G.refuel_shield_spot(w, 145, 124, 140, 121)
  check("12: pill out on a diagonal: (141,121)", k == "land" and x == 141 and y == 121)
  WALLS = { [121 * 256 + 141] = C.T_RIVER, [122 * 256 + 141] = C.T_RIVER, [122 * 256 + 140] = C.T_RIVER }
  k = G.refuel_shield_spot(w, 145, 124, 140, 121)
  check("12: diagonal, all river: river", k == "river", k)
  WALLS = {}
end

-- 13. builder.lua base_shield_pick, the last-resort side square (no exact
--     shell sim, close/order plans off): never a pill, base or boat square.
print("base_shield_pick side square")
do
  local B = require("builder")
  local sv = { C.BASE_SHIELD_CLOSE_PILL, C.BASE_SHIELD_PICK_ORDER }
  C.BASE_SHIELD_CLOSE_PILL, C.BASE_SHIELD_PICK_ORDER = false, false
  local pill = { mx = 140, my = 126, owner = "hostile", health = 8 }
  local st = { perc = { pill_threats = { { pill = pill, id = 14, dist = 5, anger = 0 } } } }
  local w = mkworld({ base3 = { 140, 122 } })
  local p, _, wx, wy = B.base_shield_pick(st, 140, 121, w)
  check("13: knob on: no side wall on the enemy base square", p == nil and wx == nil, tostring(wx) .. "," .. tostring(wy))
  C.REFUEL_REJECT_UNSHIELDABLE = false
  p, _, wx, wy = B.base_shield_pick(st, 140, 121, w)
  check("13: knob off: the old pick (the base square)", p ~= nil and wx == 140 and wy == 122, tostring(wx) .. "," .. tostring(wy))
  C.REFUEL_REJECT_UNSHIELDABLE = KNOB
  w = mkworld({ pills = { [30] = { mx = 140, my = 122, owner = "hostile", health = 0 } } })
  p, _, wx = B.base_shield_pick(st, 140, 121, w)
  check("13: knob on: no side wall on a pill square", p == nil and wx == nil, tostring(wx))
  w = mkworld()
  p, _, wx, wy = B.base_shield_pick(st, 140, 121, w)
  check("13: grass side square still picked", p ~= nil and wx == 140 and wy == 122, tostring(wx) .. "," .. tostring(wy))
  C.BASE_SHIELD_CLOSE_PILL, C.BASE_SHIELD_PICK_ORDER = sv[1], sv[2]
end

-- 15. C.BSV2_WATER_WALL: the planner's square rule, the road step, and
-- the tree need with the road (Andrew 2026-12-11: "water should get road
-- then blockers").
print("water walls")
do
  local BSV2 = require("base_shield_v2")
  local B = require("builder")
  local RFF = require("refuel_fire_fallback")
  local w = mkworld()
  WALLS = { [121 * 256 + 141] = C.T_SWAMP, [122 * 256 + 141] = C.T_RIVER,
            [122 * 256 + 139] = C.T_GRASS + 0x40 }
  check("15: swamp takes a wall", BSV2.square_class(w, 141, 121) == "can", BSV2.square_class(w, 141, 121))
  check("15: river is road then wall", BSV2.square_class(w, 141, 122) == "river", BSV2.square_class(w, 141, 122))
  check("15: the pick agrees (swamp land, river river)",
        G.refuel_shield_square(w, 141, 121) == "land" and G.refuel_shield_square(w, 141, 122) == "river")
  check("15: a mined square takes no wall (planner and pick)",
        BSV2.square_class(w, 139, 122) == nil and G.refuel_shield_square(w, 139, 122) == nil)
  C.BSV2_WATER_WALL = false
  check("15: knob off: river and swamp take no wall",
        BSV2.square_class(w, 141, 121) == nil and BSV2.square_class(w, 141, 122) == nil
          and G.refuel_shield_square(w, 141, 122) == nil)
  C.BSV2_WATER_WALL = true
  -- the sustain schedule: road first, then the wall
  local S = { walls = { { mx = 141, my = 122 } }, built = {} }
  local wk, cost, kind = B.bsv2_work({}, w, S, 50)
  check("15: river wall square: the road first (2 trees)",
        wk and kind == "road" and cost == C.ROAD_BUILD_TERRAIN[C.T_RIVER] and cost == 2,
        tostring(kind) .. "/" .. tostring(cost))
  WALLS[122 * 256 + 141] = C.T_ROAD
  wk, cost, kind = B.bsv2_work({}, w, S, 50)
  check("15: the road laid: build the wall", kind == "build" and cost == C.BASE_SHIELD_BUILD_COST,
        tostring(kind) .. "/" .. tostring(cost))
  -- shield_verdict counts the road in the tree need
  WALLS[122 * 256 + 141] = C.T_RIVER
  local old_pick, old_forests = B.base_shield_pick, B.bss_forests
  B.base_shield_pick = function()
    return { mx = 145, my = 126 }, 7, 141, 122, { { mx = 141, my = 122 } }, nil
  end
  B.bss_forests = function() return {} end
  local ok, why, det = RFF.shield_verdict({ builder = { mode = "idle" } }, w,
    { trees = 3, man_status = C.LGM_INTANK }, 140, 121, true)
  check("15: river wall, 3 trees: no_wood need=4", ok == false and why == "no_wood" and det:find("need=4") ~= nil,
        tostring(why) .. " " .. tostring(det))
  ok, why, det = RFF.shield_verdict({ builder = { mode = "idle" } }, w,
    { trees = 4, man_status = C.LGM_INTANK }, 140, 121, true)
  check("15: river wall, 4 trees: shield", ok == true, tostring(why) .. " " .. tostring(det))
  B.base_shield_pick, B.bss_forests = old_pick, old_forests
  -- a river square the man cannot walk to (walk sim -1) takes no road:
  -- the planner and the spot share base_shield_v2.river_reach_ok
  check("15: no walk sim: river reachable", BSV2.river_reach_ok(140, 121, 141, 122) == true)
  -- E and S of the pad deep sea: SE (river) is the only spot
  WALLS[121 * 256 + 141] = C.T_DEEPSEA
  WALLS[122 * 256 + 140] = C.T_DEEPSEA
  local reach = -1
  _G.cpf_lgm_travel_ticks_map = function() return reach end
  check("15: walk sim -1: river not reachable", BSV2.river_reach_ok(140, 121, 141, 122) == false)
  check("15: the spot skips an unreachable river square",
        G.refuel_shield_spot(w, 145, 126, 140, 121) == nil, tostring(G.refuel_shield_spot(w, 145, 126, 140, 121)))
  reach = 40
  local k, sx, sy = G.refuel_shield_spot(w, 145, 126, 140, 121)
  check("15: walk sim 40: the spot takes the river square", k == "river" and sx == 141 and sy == 122,
        tostring(k) .. " " .. tostring(sx) .. "," .. tostring(sy))
  _G.cpf_lgm_travel_ticks_map = nil
  WALLS = {}
end

-- 14. Cost: one call per base per refuel pass.
print("cost")
do
  local w = mkworld({ pills = { [20] = { mx = 150, my = 125, owner = "hostile", health = 8 },
                                [21] = { mx = 130, my = 118, owner = "neutral", health = 8 } } })
  local info = mkinfo(C.LGM_INTANK)
  local st = {}
  local N = 20000
  local t0 = os.clock()
  for _ = 1, N do G.refuel_unshieldable(st, w, info, 140, 121) end
  local us = (os.clock() - t0) * 1e6 / N
  print(string.format("  refuel_unshieldable: %.2f us/call (3 pills, 1 shooting, land spot)", us))
  check("14: under 50 us a call", us < 50, us)
end

print(string.format("%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
