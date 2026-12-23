-- =========================================================================
-- test_blitz_soldier_skip_build.lua -- C.BLITZ_SOLDIER_SKIP_SOLO_BUILD
-- (Andrew 2026-12-08, HELM): a committed blitz soldier commits its
-- negotiated spot from its own solo take's build substates (gather_trees,
-- detree, build_walls) too, and goes straight to the blitz (approach).
-- Arena A job 4, bot1: gather_trees at t=3560 while negotiating, bac at
-- t=3561, BLITZ_COMMIT only at t=3812 (the 250-tick no-progress exit).
--   1. knob defaults: HELM true, mast and keel false;
--   2. attack.blitz_soldier_precommit_sub, knob on and off;
--   3. attack.update_attack_substate: a committed soldier in gather_trees
--      goes to approach on its negotiated spot (knob on) / stays (knob off).
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_blitz_soldier_skip_build.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.print2 = _G.print2 or function() end
_G.get_terrain = _G.get_terrain or function() return 4 end   -- road everywhere

local C  = require("constants")
local AS = require("ally_state")
local SQ = require("squad")
local U  = require("util")
U.ttype      = function() return 4 end   -- road everywhere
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

local KNOB0 = C.BLITZ_SOLDIER_SKIP_SOLO_BUILD

print("1. knobs")
check("BLITZ_SOLDIER_SKIP_SOLO_BUILD default true (HELM)", KNOB0 == true)
check("PRESETS.mast = false", C.PRESETS.mast.BLITZ_SOLDIER_SKIP_SOLO_BUILD == false)
check("PRESETS.keel = false", C.PRESETS.keel.BLITZ_SOLDIER_SKIP_SOLO_BUILD == false)

print("2. blitz_soldier_precommit_sub")
do
  C.BLITZ_SOLDIER_SKIP_SOLO_BUILD = true
  for _, s in ipairs({ "plan_position", "approach", "gather_trees", "detree", "build_walls" }) do
    check("on: " .. s .. " commits", A.blitz_soldier_precommit_sub(s) == true)
  end
  for _, s in ipairs({ "blitz_wait", "charge", "aim", "shoot_pill" }) do
    check("on: " .. s .. " does not", A.blitz_soldier_precommit_sub(s) == false)
  end
  C.BLITZ_SOLDIER_SKIP_SOLO_BUILD = false
  for _, s in ipairs({ "plan_position", "approach" }) do
    check("off: " .. s .. " commits", A.blitz_soldier_precommit_sub(s) == true)
  end
  for _, s in ipairs({ "gather_trees", "detree", "build_walls" }) do
    check("off: " .. s .. " does not (as before)", A.blitz_soldier_precommit_sub(s) == false)
  end
  C.BLITZ_SOLDIER_SKIP_SOLO_BUILD = KNOB0
end

print("3. update_attack_substate: committed soldier in gather_trees")
A.advance_pill_eval_chunk = function() return "in_progress" end
do
  local ME, CMDR, PID, NOW = 1, 0, 4, 3562
  local function world()
    return { pills = { [PID] = { mx = 140, my = 125, health = 15, owner = "hostile" } },
             pill_at = {}, bases = {}, tanks = {} }
  end
  local INFO = { player_number = ME, armour = 40, shells = 40, carried_pills = 0,
                 mines = 0, trees = 0, tankx = 129 * 256, tanky = 116 * 256,
                 man_status = C.LGM_INTANK, objects = {}, gameinfo = {},
                 direction = 0, tank_angle = 0, speed = 0 }
  local function run(knob)
    C.BLITZ_SOLDIER_SKIP_SOLO_BUILD = knob
    AS.init()
    AS.set_info(CMDR, NOW, { goal = "attack_pill", target = tostring(PID), role = "c",
                             sqst = "blitz", sub = "plan_position" })
    local g = { kind = "attack_pill", target_id = PID, mx = 140, my = 125,
                substate = "gather_trees", _blitz = true,
                _trees_for_walls = 4, _gather_start = NOW - 2,
                _gather_last_progress = NOW - 2, _gather_last_trees = 0 }
    local st = { tick = NOW, phase = "mid", goal = g, squad_role = "s",
                 squad_cmdr = CMDR, squad_blitz_target = PID, squad_blitz_accepted = CMDR,
                 squad_blitz_engage_mx = 134, squad_blitz_engage_my = 120,
                 squad_blitz_engage_fx = 134.8313, squad_blitz_engage_fy = 120.7434,
                 _pill_eval_cache = {}, _pill_eval_progress = {} }
    local ok, err = xpcall(function() return A.update_attack_substate(g, st, world(), INFO) end, debug.traceback)
    return g, ok, err
  end
  local g, ok, err = run(true)
  check("on: no error", ok, err)
  check("on: committed (_blitz_started)", g._blitz_started == true, g._blitz_started)
  check("on: left gather_trees", g.substate ~= "gather_trees", g.substate)
  check("on: negotiated standoff taken", g.standoff_mx == 134 and g.standoff_my == 120,
        string.format("(%s,%s)", tostring(g.standoff_mx), tostring(g.standoff_my)))
  check("on: gather timers dropped", g._gather_start == nil and g._trees_for_walls == nil)
  local g2, ok2, err2 = run(false)
  check("off: no error", ok2, err2)
  check("off: not committed (as before)", g2._blitz_started == nil, g2._blitz_started)
  check("off: no negotiated standoff", g2.standoff_mx == nil, g2.standoff_mx)
  C.BLITZ_SOLDIER_SKIP_SOLO_BUILD = KNOB0
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
