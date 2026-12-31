-- C.BLITZ_COUNT_ON_COMMIT: a low-armour soldier that was just accepted keeps
-- the take. Recorded case 20261229_024734 p6 t=3510: armour 5, C1 on the 15 HP
-- pill 13 at (128,142), spot (135.65,144.42). Before: accepted and dropped on
-- the same think, 31 times.  Run: luajit test_blitz_count_on_commit.lua
package.path = "./?.lua;" .. package.path
local C  = require("constants")
local AS = require("ally_state")
local U  = require("util")
U.ttype, U.ttype_peek = function() return 4 end, function() return 4 end
_G.gh_threat = setmetatable({}, { __index = function() return function() return 0 end end })
_G.cpf_influence_at = function() return 0 end
_G.cpf_simulate_shot_angle = function() return {} end
_G.cpf_simulate_shot = function() return {} end
local A  = require("attack")
A.advance_pill_eval_chunk = function() return "in_progress" end
local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1 else fail = fail + 1; print("  FAIL " .. name .. " got " .. tostring(got)) end
end
local ME, CMDR, PID, NOW = 6, 1, 13, 3510
local function run(knob, accepted)
  C.BLITZ_COUNT_ON_COMMIT = knob
  AS.init()
  AS.set_info(CMDR, NOW, { goal = "attack_pill", target = tostring(PID), role = "c", sqst = "blitz", sub = "approach" })
  AS.set_handshake(CMDR, NOW, "bac", "6,12")
  local world = { pills = { [PID] = { mx = 128, my = 142, health = 15, owner = "neutral" } }, pill_at = {}, bases = {}, tanks = {} }
  world.pill_at[142 * 256 + 128] = { { id = PID, pill = world.pills[PID] } }
  local info = { player_number = ME, armour = 5, shells = 9, carried_pills = 0, mines = 3, trees = 20,
                 tankx = 134 * 256 + 200, tanky = 144 * 256 + 128, man_status = C.LGM_INTANK, objects = {},
                 gameinfo = {}, direction = 221, tank_angle = 221, speed = 0 }
  local g = { kind = "attack_pill", target_id = PID, mx = 128, my = 142, substate = "plan_position" }
  local st = { tick = NOW, phase = "mid", goal = g, _pill_eval_cache = {}, _pill_eval_progress = {},
               blitz_calls = { [CMDR] = { pill = PID, tick = NOW - 80 } } }
  if accepted then
    st.squad_role, st.squad_cmdr, st.squad_blitz_target, st.squad_blitz_accepted = "s", CMDR, PID, CMDR
    st.squad_blitz_engage_mx, st.squad_blitz_engage_my = 135, 144
    st.squad_blitz_engage_fx, st.squad_blitz_engage_fy = 135.6479, 144.4153
  else
    g.substate = "approach"
    g.standoff_mx, g.standoff_my, g.standoff_fx, g.standoff_fy = 135, 144, 135.6479, 144.4153
  end
  local ok, err = xpcall(function() return A.update_attack_substate(g, st, world, info) end, debug.traceback)
  check("no error", ok, err)
  return st.goal, st
end
local g, st = run(true, true)
check("on: keeps the take", g.kind == "attack_pill" and g.substate == "approach", g.kind .. "/" .. tostring(g.substate))
check("on: keeps the invite", st.squad_blitz_accepted == CMDR)
g, st = run(false, true)
check("off: the recorded drop", g.kind == "none" and st.squad_blitz_accepted == nil, g.kind)
g = run(true, false)
check("on: a solo take at 5 armour is still dropped", g.kind == "none", g.kind)
check("off in presets", C.PRESETS.keel.BLITZ_COUNT_ON_COMMIT == false and C.PRESETS.mast.BLITZ_COUNT_ON_COMMIT == false)
print(string.format("%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
