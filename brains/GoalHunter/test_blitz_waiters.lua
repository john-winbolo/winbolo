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
for _, k in ipairs{ "BLITZ_WAITERS_NOT_CREW", "BLITZ_HOLD_GIVE_UP" } do
  check(k .. " off in presets", C.PRESETS.keel[k] == false and C.PRESETS.mast[k] == false)
end
print(string.format("%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
