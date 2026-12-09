-- =========================================================================
-- test_blitz_reject_unsafe.lua -- C.BLITZ_REJECT_NO_SAFE_SPOT (Andrew Dec 8
-- 2026, g06 case: I:/dh_oil50_20261208_1702/g06 bot1 t=3930, blitz
-- commander on pill #2 at (128,113); the decoy re-pick left 4 spots and
-- the winner (135,113) was in enemy ground).
-- A spot is UNSAFE when (A or C) and B:
--   A = a live non-target pill that is not ours has it in PILL_FIRE_RANGE;
--   B = enemy ground (plan_position's "infl" term _infl_adj > 0);
--   C = an enemy tank we see within BLITZ_REJECT_ENEMY_TANK_RANGE tiles.
--   1. knob defaults: HELM on, mast and keel off, range 8; C_NAMES;
--   2. M.blitz_spot_unsafe: A+B, C+B, A without B, B alone, target pill,
--      friendly pill, dead pill, tank just out of range;
--   3. M.blitz_reject_no_safe_spot: all unsafe => cancel; one safe => no
--      cancel; not a commander / solo / after GO => no cancel; knob off =>
--      no cancel;
--   4. plan_position (update_attack_substate): all unsafe => goal cleared,
--      pill held off; one safe => that safe spot is picked (knob off: the
--      old pick).
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_blitz_reject_unsafe.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.print2 = _G.print2 or function() end
_G.get_terrain = _G.get_terrain or function() return 4 end   -- road everywhere
_G.cpf_estimate_cost = _G.cpf_estimate_cost or function() return 5 end

local C  = require("constants")
local U  = require("util")
U.ttype      = function() return 4 end
U.ttype_peek = function() return 4 end
local A  = require("attack")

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

print("1. knobs")
check("BLITZ_REJECT_NO_SAFE_SPOT default true (HELM)", C.BLITZ_REJECT_NO_SAFE_SPOT == true)
check("BLITZ_REJECT_ENEMY_TANK_RANGE = 8", C.BLITZ_REJECT_ENEMY_TANK_RANGE == 8)
for _, p in ipairs({ "mast", "keel" }) do
  check("PRESETS." .. p .. " off", C.PRESETS[p].BLITZ_REJECT_NO_SAFE_SPOT == false)
end
do
  local names = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do names[n] = true end
  for _, k in ipairs({ "BLITZ_REJECT_NO_SAFE_SPOT", "BLITZ_REJECT_ENEMY_TANK_RANGE" }) do
    check(k .. " in C_NAMES", names[k] == true)
  end
end

-- The g06 geometry: target #2 at (128,113); candidate (135,113).
local function mk_world(extra)
  local w = { pills = { [2] = { mx = 128, my = 113, health = 15, owner = "neutral" } } }
  for id, p in pairs(extra or {}) do w.pills[id] = p end
  return w
end
local function spot(mx, my, infl)
  return { has_los = true, mx = mx, my = my, cx = mx + 0.5, cy = my + 0.5, _infl_adj = infl,
           total_score = 0, deg = 0 }
end
local function tank(id, mx, my)
  return { id = id, mx = mx, my = my, wx = mx * 256 + 128, wy = my * 256 + 128 }
end
local ENEMY_GROUND, OWN_GROUND, NO_GROUND = 5, -5, 0

print("2. blitz_spot_unsafe")
do
  local st = { tick = 3930, perc = { enemy_tanks = {} } }
  -- A + B: hostile pill 5 tiles away on enemy ground.
  local w = mk_world({ [7] = { mx = 140, my = 113, health = 10, owner = "hostile" } })
  local bad, why, pid = A.blitz_spot_unsafe(st, w, 2, spot(135, 113, ENEMY_GROUND))
  check("A+B unsafe (hostile pill 5 tiles)", bad == true and why == "A" and pid == 7, tostring(bad) .. "/" .. tostring(why))
  -- neutral counts too
  local wn = mk_world({ [7] = { mx = 140, my = 113, health = 10, owner = "neutral" } })
  check("A+B unsafe (neutral pill)", A.blitz_spot_unsafe(st, wn, 2, spot(135, 113, ENEMY_GROUND)) == true)
  -- A without B: own ground, or zero influence
  check("A without B (own ground) safe", A.blitz_spot_unsafe(st, w, 2, spot(135, 113, OWN_GROUND)) == false)
  check("A without B (no ground) safe", A.blitz_spot_unsafe(st, w, 2, spot(135, 113, NO_GROUND)) == false)
  -- B alone: no pill, no tank
  check("B alone safe", A.blitz_spot_unsafe(st, mk_world(), 2, spot(135, 113, ENEMY_GROUND)) == false)
  -- The target pill itself does not count.
  check("target pill is not A", A.blitz_spot_unsafe(st, mk_world(), 2, spot(130, 113, ENEMY_GROUND)) == false)
  -- Our own (friendly) pill, a dead pill, a pill in a tank do not count.
  local wf = mk_world({ [7] = { mx = 140, my = 113, health = 10, owner = "friendly" },
                        [8] = { mx = 138, my = 113, health = 0, owner = "hostile" },
                        [9] = { mx = 137, my = 113, health = 10, owner = "hostile", in_tank = true } })
  check("friendly / dead / carried pills not A", A.blitz_spot_unsafe(st, wf, 2, spot(135, 113, ENEMY_GROUND)) == false)
  -- Pill just out of fire range (8.5 tiles).
  local wfar = mk_world({ [7] = { mx = 144, my = 113, health = 10, owner = "hostile" } })
  check("pill 9 tiles away not A", A.blitz_spot_unsafe(st, wfar, 2, spot(135, 113, ENEMY_GROUND)) == false)
  -- C + B: enemy tank 7 tiles away.
  st.perc.enemy_tanks = { tank(3, 142, 113) }
  local b2, why2, _, _, eid = A.blitz_spot_unsafe(st, mk_world(), 2, spot(135, 113, ENEMY_GROUND))
  check("C+B unsafe (tank 7 tiles)", b2 == true and why2 == "C" and eid == 3, tostring(b2) .. "/" .. tostring(why2))
  check("C without B safe", A.blitz_spot_unsafe(st, mk_world(), 2, spot(135, 113, OWN_GROUND)) == false)
  -- Tank exactly 8 tiles: in; 8.25 (the g06 (143,115) sighting) out.
  st.perc.enemy_tanks = { tank(3, 143, 113) }
  check("tank 8 tiles in range", A.blitz_spot_unsafe(st, mk_world(), 2, spot(135, 113, ENEMY_GROUND)) == true)
  st.perc.enemy_tanks = { tank(3, 143, 115) }
  check("tank 8.25 tiles out of range", A.blitz_spot_unsafe(st, mk_world(), 2, spot(135, 113, ENEMY_GROUND)) == false)
  -- A and C together
  st.perc.enemy_tanks = { tank(3, 142, 113) }
  local _, why3 = A.blitz_spot_unsafe(st, w, 2, spot(135, 113, ENEMY_GROUND))
  check("A and C reported as AC", why3 == "AC", why3)
end

print("3. blitz_reject_no_safe_spot")
do
  local function cmdr_goal()
    return { kind = "attack_pill", target_id = 2, _blitz = true, _blitz_cmdr = true }
  end
  local st = { tick = 3930, perc = { enemy_tanks = { tank(3, 142, 113) } } }
  local w = mk_world()
  local all_bad = { spot(135, 113, ENEMY_GROUND), spot(136, 115, ENEMY_GROUND) }
  local one_ok  = { spot(135, 113, ENEMY_GROUND), spot(121, 110, OWN_GROUND) }
  check("all unsafe => cancel", A.blitz_reject_no_safe_spot(st, w, cmdr_goal(), all_bad) == true)
  check("one safe => no cancel", A.blitz_reject_no_safe_spot(st, w, cmdr_goal(), one_ok) == false)
  check("no candidates => no cancel", A.blitz_reject_no_safe_spot(st, w, cmdr_goal(), {}) == false)
  local g = cmdr_goal(); g._blitz_cmdr = nil
  check("soldier => no cancel", A.blitz_reject_no_safe_spot(st, w, g, all_bad) == false)
  g = cmdr_goal(); g._blitz = false
  check("not a blitz => no cancel", A.blitz_reject_no_safe_spot(st, w, g, all_bad) == false)
  g = cmdr_goal(); g._blitz_solo = true
  check("solo fall-back => no cancel", A.blitz_reject_no_safe_spot(st, w, g, all_bad) == false)
  g = cmdr_goal(); g._blitz_committed = true
  check("after GO => no cancel", A.blitz_reject_no_safe_spot(st, w, g, all_bad) == false)
  C.BLITZ_REJECT_NO_SAFE_SPOT = false
  check("knob off => no cancel", A.blitz_reject_no_safe_spot(st, w, cmdr_goal(), all_bad) == false)
  C.BLITZ_REJECT_NO_SAFE_SPOT = true
end

print("4. plan_position")
do
  -- Keep the pick plain.
  C.STANDOFF_NO_WATER    = false
  C.BLITZ_BLOCKER_PILL   = false
  C.BLITZ_NO_DOUBLE_TAKE = false
  local cpf = require("cpathfinder")
  cpf.influence_at = function(x, y) return (x >= 130) and -1 or 1 end   -- east = enemy ground
  cpf.dijkstra_lookup_by_kind = function(_, mx, my) return math.abs(mx - 113) + math.abs(my - 128) end
  local SPOTS
  A.advance_pill_eval_chunk = function(state, world, info, tmx, tmy, pid, pill)
    state._pill_eval_cache = state._pill_eval_cache or {}
    state._pill_eval_cache[pid] = { tick = state.tick or 0, spots = SPOTS, best_spot = SPOTS[1] }
    return "cached"
  end
  local function run(spots, knob)
    SPOTS = spots
    C.BLITZ_REJECT_NO_SAFE_SPOT = knob
    C.BLITZ_SPOT_RECHECK = knob   -- either knob turns on the first-pick safe filter
    local g = { kind = "attack_pill", target_id = 2, mx = 128, my = 113, substate = "plan_position",
                _blitz = true, _blitz_cmdr = true, _blitz_started = true }
    local world = mk_world()
    world.pill_at, world.bases, world.base_at, world.tanks = {}, {}, {}, {}
    world.pill_at[113 * 256 + 128] = { { id = 2, pill = world.pills[2] } }
    local info = { player_number = 1, armour = 40, shells = 28, mines = 0, trees = 20,
                   tankx = 113 * 256, tanky = 128 * 256, objects = {}, allies = 0,
                   man_status = C.LGM_INTANK }
    local st = { tick = 3930, goal = g, squad_role = "c", squad_blitz_target = 2,
                 perc = { enemy_tanks = { tank(3, 142, 113) } } }
    local ok, err = pcall(A.update_attack_substate, g, st, world, info)
    C.BLITZ_REJECT_NO_SAFE_SPOT = true
    C.BLITZ_SPOT_RECHECK = true
    return ok, err, g, st
  end
  local function s(mx, my) return { has_los = true, mx = mx, my = my, cx = mx + 0.5, cy = my + 0.5,
                                    total_score = 0, deg = 0, score = 0 } end
  -- All unsafe: two east spots on enemy ground near tank #3.
  local ok, err, g, st = run({ s(135, 113), s(136, 115) }, true)
  check("all unsafe: no error", ok, err)
  check("  goal cleared (blitz given up)",
        st._last_attack_clear ~= nil and st._last_attack_clear.reason:find("no safe standoff") ~= nil,
        st._last_attack_clear and st._last_attack_clear.reason)
  check("  no standoff set", g.standoff_mx == nil, g.standoff_mx)
  check("  pill held off the pool", A.pp_blacklisted(st, 2, 3931) == true)
  -- Knob off: the same spots still give a pick and the goal is kept.
  local _, _, g0, st0 = run({ s(135, 113), s(136, 115) }, false)
  check("knob off: east spot picked as before, goal kept",
        g0.standoff_mx ~= nil and g0.standoff_mx >= 135 and st0._last_attack_clear == nil,
        tostring(g0.standoff_mx) .. "," .. tostring(g0.standoff_my))
  -- One safe spot (own ground, far west) while the unsafe east spot still
  -- ranks first.  Fable round 4 finding 2: knobs on => the safe spot is
  -- picked at once (no re-plan at the first re-check); knobs off => the
  -- east spot, as before.
  local spots = { s(135, 113), s(100, 100) }
  local _, _, g1, st1 = run(spots, true)
  local _, _, g2 = run(spots, false)
  check("one safe: knobs on pick a west (safe) spot, knobs off the east spot, goal kept",
        g1.standoff_mx ~= nil and g1.standoff_mx < 130 and st1._last_attack_clear == nil
        and g2.standoff_mx == 135 and g2.standoff_my == 113,
        string.format("on=(%s,%s) off=(%s,%s)", tostring(g1.standoff_mx), tostring(g1.standoff_my),
                      tostring(g2.standoff_mx), tostring(g2.standoff_my)))
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
