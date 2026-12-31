-- Bots that wait for an invite to an ally's blitz do not fill its crew, and
-- the wait ends (C.BLITZ_WAITERS_NOT_CREW, C.BLITZ_HOLD_GIVE_UP). Recorded
-- case 20261229_024734 t=15340-16180: C10 on pill 4, p8 accepted, bots 1, 6,
-- 7, 9 and 11 wait.  Run: luajit test_blitz_waiters.lua
package.path = "./?.lua;" .. package.path
local C  = require("constants")
local AS = require("ally_state")
local SQ = require("squad")
local A  = require("attack")
local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1 else fail = fail + 1; print("  FAIL " .. name .. " got " .. tostring(got)) end
end
local ME, NOW = 7, 15900
local function status(extra)
  AS.init()
  AS.set_info(10, NOW, { goal = "attack_pill", target = "4", role = "c", sqst = "blitz", sub = "blitz_wait" })
  AS.set_handshake(10, NOW, "bac", "8")
  AS.set_info(8, NOW, { goal = "attack_pill", target = "4", role = "s", cmdr = "10", sqst = "join", sub = "approach" })
  for _, p in ipairs{ 1, 6, 9, 11 } do
    AS.set_info(p, NOW, { goal = "attack_pill", target = "4", role = "s", sqst = "full", sub = "plan_position" })
  end
  for p, i in pairs(extra or {}) do AS.set_info(p, NOW, i) end
  local st = { tick = NOW, blitz_calls = { [10] = { pill = 4, tick = 15323 } },
               goal = { kind = "attack_pill", target_id = 4, mx = 134, my = 114, substate = "plan_position" } }
  local info = { player_number = ME, armour = 40, shells = 34, mines = 7, trees = 15, carried_pills = 0,
                 tankx = 118 * 256 + 128, tanky = 123 * 256 + 128 }
  SQ.update(st, info, NOW, { pills = { [4] = { mx = 134, my = 114, health = 15, owner = "hostile" } } })
  return st.squad_status, st
end
local s, st = status()
check("a waiter offers to join", s == "nego" and st.squad_negotiate_cmdr == 10, s)
C.BLITZ_WAITERS_NOT_CREW = false
s = status()
check("off: the deadlock (full)", s == "full", s)
C.BLITZ_WAITERS_NOT_CREW = true
local j = { goal = "attack_pill", target = "4", role = "s", cmdr = "10", sqst = "join", sub = "approach" }
s = status({ [6] = j, [9] = j })
check("three real soldiers: full", s == "full", s)
check("a harasser still counts", not SQ.uninvited_waiter({ goal = "attack_pill", role = "h", sub = "plan_position" }))
check("a soldier on its way still counts", not SQ.uninvited_waiter({ goal = "attack_pill", role = "s", sub = "approach" }))
-- the wait ends
local function hold(from, to, st2, g)
  for t = from, to do if A.blitz_hold_expired(st2, g, t) then return t end end
end
local s2, g = {}, { target_id = 4 }
local n = C.SQUAD_BLITZ_NEGOTIATE_TIMEOUT_TICKS
check("gives up on time", hold(1000, 2000, s2, g) == 1000 + n)
check("pill off the list", (s2._pp_blacklist or {})[4] == 1000 + n + C.SQUAD_BLITZ_NEGOTIATE_REJECT_TICKS)
check("an open offer keeps the wait", hold(1000, 2000, { squad_negotiate_pill = 4 }, { target_id = 4 }) == nil)
C.BLITZ_HOLD_GIVE_UP = false
check("off: waits for ever", hold(1000, 3000, {}, { target_id = 4 }) == nil)
-- C.BLITZ_ASKERS_NOT_CREW (2026-12-31, zzbwt00 t=148-1000): four bots have
-- asked C10 and wait for its answer. An ask takes no crew spot.
local ask = { goal = "attack_pill", target = "4", role = "s", cmdr = "10", sqst = "nego", sub = "plan_position" }
local none = { goal = "refuel", role = "s", sqst = "free" }
s, st = status({ [8] = ask, [1] = ask, [6] = ask, [9] = ask, [11] = none })
check("four open asks: the fifth asks too", s == "nego" and st.squad_negotiate_cmdr == 10, s)
C.BLITZ_ASKERS_NOT_CREW = false
s = status({ [8] = ask, [1] = ask, [6] = ask, [9] = ask, [11] = none })
check("off: asks fill the crew", s == "full", s)
C.BLITZ_ASKERS_NOT_CREW = true
s = status({ [6] = j, [9] = j, [1] = ask })
check("three in the crew plus an ask: full", s == "full", s)
-- C.BLITZ_SWITCH_KEEPS_CREW: we lead pill 4 and C6 calls for a cheaper pill 3
local function lead(ally)
  AS.init()
  AS.set_info(6, NOW, { goal = "attack_pill", target = "3", role = "c", sqst = "blitz", sub = "approach" })
  if ally then AS.set_info(9, NOW, ally) end
  local st3 = { tick = NOW, blitz_calls = { [6] = { pill = 3, tick = NOW - 60 } }, _my_blitz_call = 4,
                _my_blitz_call_tick = NOW - 10, squad_commander_pill = 4,
                goal = { kind = "attack_pill", target_id = 4, mx = 134, my = 114, substate = "approach" },
                cost_cache = { ["6:4"] = { _p = 6, _id = 4, cost = 112 }, ["6:3"] = { _p = 6, _id = 3, cost = 77 } } }
  local info = { player_number = ME, armour = 40, shells = 34, mines = 7, trees = 15, carried_pills = 0,
                 tankx = 118 * 256 + 128, tanky = 123 * 256 + 128 }
  SQ.update(st3, info, NOW, { pills = { [4] = { mx = 134, my = 114, health = 15, owner = "hostile" },
                                        [3] = { mx = 129, my = 122, health = 15, owner = "hostile" } } })
  return st3._blitz_switch_to, st3.squad_role
end
local mine  = { goal = "attack_pill", target = "4", role = "s", cmdr = "7", sqst = "nego", sub = "plan_position" }
local other = { goal = "attack_pill", target = "3", role = "s", cmdr = "6", sqst = "nego", sub = "plan_position" }
local to, role = lead(mine)
check("an ally asked us: we keep our call", to == nil and role == "c", to)
check("nobody asked us: switch to C6", lead(nil) == 6)
check("the ally asked C6, not us: switch", lead(other) == 6)
C.BLITZ_SWITCH_KEEPS_CREW = false
check("off: switch although an ally asked", lead(mine) == 6)
-- C.BLITZ_ANSWER_GOAL_CALL (2026-12-31, zzbwt04 t=75-131): our goal is C10's
-- pill 4, and C1 calls for pill 12, which is nearer.
local function two_calls()
  AS.init()
  AS.set_info(10, NOW, { goal = "attack_pill", target = "4", role = "c", sqst = "blitz", sub = "approach" })
  AS.set_info(1, NOW, { goal = "attack_pill", target = "12", role = "c", sqst = "blitz", sub = "approach" })
  local st4 = { tick = NOW, blitz_calls = { [10] = { pill = 4, tick = NOW - 60 }, [1] = { pill = 12, tick = NOW - 40 } },
                goal = { kind = "attack_pill", target_id = 4, mx = 134, my = 114, substate = "plan_position" } }
  local info = { player_number = ME, armour = 40, shells = 34, mines = 7, trees = 15, carried_pills = 0,
                 tankx = 118 * 256 + 128, tanky = 123 * 256 + 128 }
  SQ.update(st4, info, NOW, { pills = { [4] = { mx = 134, my = 114, health = 15, owner = "hostile" },
                                        [12] = { mx = 129, my = 122, health = 15, owner = "hostile" } } })
  return st4.squad_status, st4.squad_negotiate_cmdr
end
local ss, sc = two_calls()
check("two calls: answers the one on its goal pill", ss == "nego" and sc == 10, tostring(ss) .. "/" .. tostring(sc))
C.BLITZ_ANSWER_GOAL_CALL = false
ss, sc = two_calls()
check("off: busy for the nearer call", ss == "bz" and sc == nil, tostring(ss) .. "/" .. tostring(sc))
C.BLITZ_ANSWER_GOAL_CALL = true
for _, k in ipairs{ "BLITZ_WAITERS_NOT_CREW", "BLITZ_HOLD_GIVE_UP", "BLITZ_ASKERS_NOT_CREW", "BLITZ_SWITCH_KEEPS_CREW", "BLITZ_ANSWER_GOAL_CALL" } do
  check(k .. " off in presets", C.PRESETS.keel[k] == false and C.PRESETS.mast[k] == false)
end
print(string.format("%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
