-- C.ORDER_NO_TANK_FIGHT: a person's order is not left for a
-- tank fight; the bot backs off from a tank that hits it and then goes on.
-- Recorded case 20261229_024734 p13 t=27509.  Run: luajit test_order_no_tank_fight.lua
package.path = "./?.lua;" .. package.path
local C = require("constants")
_G.print2 = _G.print2 or function() end
local O = require("orders")
local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1 else fail = fail + 1; print("  FAIL " .. name .. " got " .. tostring(got)) end
end
C.BOT_COMMANDS_ENABLED, C.ORDER_OBEY_NOW = true, true
C.ORDER_NO_TANK_FIGHT = true
local NOW = 1000
local world = { pills = { [2] = { mx = 103, my = 140, health = 15, owner = "hostile" } }, bases = {} }
local info = { tankx = 113 * 256 + 128, tanky = 133 * 256 + 128, armour = 30, shells = 20 }
local function st(o)
  o = o or {}
  return { tick = NOW, _last_damage_tick = o.hit or NOW - 5,
           goal = o.goal or { kind = "attack_pill", target_id = 2, mx = 103, my = 140, substate = o.sub or "approach" },
           perc = { enemy_tanks = { { id = 9, mx = o.ex or 109, my = o.ey or 136 } } },
           _order = { kind = o.kind or "attack_pill", tkind = "pill", tid = 2, sender = o.sender or 4, hold = o.hold } }
end
local function retreats(o)
  local s = st(o); O.tank_retreat(s, world, info, NOW); return s._order_retreat ~= nil, s
end
check("a person's order", O.no_tank_fight(st()))
check("not for a scenario hint", not O.no_tank_fight(st{ sender = 255 }))
check("not for a tank order", not O.no_tank_fight(st{ kind = "attack_tank" }))
check("not for a defend order", not O.no_tank_fight(st{ kind = "defend_pill" }))
check("not for a go-there hold", not O.no_tank_fight(st{ kind = "goto_tile", hold = true }))
check("no order", not O.no_tank_fight({}))
check("retreat: hit, tank on the road", (retreats()))
check("drive on: the road leads away from the tank", not retreats{ ex = 114, ey = 128 })
check("retreat: same tank, parked at the pill", (retreats{ ex = 114, ey = 128, sub = "in_range_position" }))
check("no retreat while the shots go out", not retreats{ sub = "shoot_pill" })
check("no retreat without a hit", not retreats{ hit = NOW - 200 })
check("no retreat from a far tank", not retreats{ ex = 100, ey = 143 })
local _, s = retreats()
check("asks for a replan", s._force_replan_reason == "order_retreat", s._force_replan_reason)
check("retreat breaks the take", O.breaks_lock(s, { kind = "take_cover" }))
s._last_damage_tick = NOW - 200; O.tank_retreat(s, world, info, NOW)
check("ends without hits", s._order_retreat == nil)
check("cover does not break the take then", not O.breaks_lock(s, { kind = "take_cover" }))
_, s = retreats()
s._last_damage_tick = NOW + 600; O.tank_retreat(s, world, info, NOW + 600)
check("ends after the longest time", s._order_retreat == nil)
O.tank_retreat(s, world, info, NOW + 601)
check("no new retreat right after", s._order_retreat == nil)
s = st(); s._order.refuel_first = "armour"
check("refuel for armour breaks the take", O.breaks_lock(s, { kind = "refuel_at_base" }))
C.ORDER_NO_TANK_FIGHT = false
check("knob off: no rule", not O.no_tank_fight(st()) and not retreats())
check("knob off: the take keeps its lock", not O.breaks_lock(s, { kind = "refuel_at_base" }))
check("off in presets", C.PRESETS.keel.ORDER_NO_TANK_FIGHT == false
      and C.PRESETS.mast.ORDER_NO_TANK_FIGHT == false)
print(string.format("%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
