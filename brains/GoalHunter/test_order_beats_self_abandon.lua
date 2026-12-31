-- =========================================================================
-- test_order_beats_self_abandon.lua -- standalone unit test for knob
-- C.ORDER_BEATS_SELF_ABANDON (Andrew 2026-12-18, order_handoff_busy).
-- A person's attack_pill order wins over the bot's own give-up on that
-- pill:
--   * attack.pp_blacklisted ignores the pill's self-abandon hold while a
--     person's order on it is held (not a scenario hint, not a tick-budget
--     sweep kill);
--   * orders.busy says "taking pill" for a bot on that order inside the
--     pill's fire, so it makes no handoff bid on a new auction.
-- Case: order_handoff_busy, A at (109,115), pill #1 at (106,106).
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_order_beats_self_abandon.lua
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
package.loaded["print2"] = setmetatable({ set_tick = function() end },
  { __call = function() end })
_G.print2 = function() end
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 1
_G.OBJECT_NEUTRAL = _G.OBJECT_NEUTRAL or 4

local C   = require("constants")
local A   = require("attack")
local ORD = require("orders")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

local PID = 1
local function order(sender)
  return { oid = 7, kind = "attack_pill", tid = PID, sender = sender or 2 }
end
local function state_with(o, until_t)
  return { tick = 300, _order = o, _pp_blacklist = { [PID] = until_t or 762 } }
end

print("knob defaults")
check("ORDER_BEATS_SELF_ABANDON on (HELM)", C.ORDER_BEATS_SELF_ABANDON == true,
      C.ORDER_BEATS_SELF_ABANDON)
check("PRESETS.mast off", C.PRESETS.mast.ORDER_BEATS_SELF_ABANDON == false,
      C.PRESETS.mast.ORDER_BEATS_SELF_ABANDON)
check("PRESETS.keel off", C.PRESETS.keel.ORDER_BEATS_SELF_ABANDON == false,
      C.PRESETS.keel.ORDER_BEATS_SELF_ABANDON)

print("blacklist (knob on)")
check("own pick: self-abandon still holds the pill",
      A.pp_blacklisted(state_with(nil), PID) == true)
check("person's order on the pill: hold ignored",
      A.pp_blacklisted(state_with(order()), PID) == false)
local s = state_with(order())
A.pp_blacklisted(s, PID)
check("ignored hold is kept (it still counts once the order ends)", s._pp_blacklist[PID] == 762,
      s._pp_blacklist[PID])
check("scenario hint: hold kept",
      A.pp_blacklisted(state_with(order(ORD.HINT_SENDER)), PID) == true)
local o2 = order(); o2.tid = 5
check("order on another pill: hold kept", A.pp_blacklisted(state_with(o2), PID) == true)
s = state_with(order())
s._pp_blacklist_budget = { [PID] = true }
check("tick-budget sweep kill: hold kept", A.pp_blacklisted(s, PID) == true)
check("expired hold: free", A.pp_blacklisted(state_with(nil, 100), PID) == false)

print("busy (knob on)")
local function take_state(o, tx, ty, sub)
  return { tick = 300, _order = o, orders = {},
           goal = { kind = "attack_pill", substate = sub or "approach",
                    target_id = PID, mx = 106, my = 106 } },
         { tankx = tx * 256 + 128, tanky = ty * 256 + 128, man_status = C.LGM_INTANK }
end
local st, info = take_state(order(), 106, 113)
local b, why = ORD.busy(st, info)
check("ordered take, 7 squares from the pill: busy (taking pill)",
      b == true and why == "taking pill", tostring(b) .. "/" .. tostring(why))
st, info = take_state(order(), 112, 120)
b = ORD.busy(st, info)
check("ordered take, 15 squares out (order_handoff_relief): not busy", b == false, b)
st, info = take_state(nil, 106, 113)
b = ORD.busy(st, info)
check("own pick in the fire, setting up: not busy", b == false, b)
st, info = take_state(order(ORD.HINT_SENDER), 106, 113)
b = ORD.busy(st, info)
check("scenario hint in the fire: not busy", b == false, b)
st, info = take_state(order(), 106, 113)
b = ORD.busy(st, info, true)
check("caution retreat: never busy", b == false, b)

print("knob off")
C.ORDER_BEATS_SELF_ABANDON = false
check("off: person's order does not lift the hold",
      A.pp_blacklisted(state_with(order()), PID) == true)
st, info = take_state(order(), 106, 113)
b = ORD.busy(st, info)
check("off: ordered take in the fire, setting up: not busy", b == false, b)
C.ORDER_BEATS_SELF_ABANDON = true

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
