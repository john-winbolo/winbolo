-- =========================================================================
-- test_steal_yield_drops_grant.lua -- standalone unit tests (2026-12-18) for
-- C.STEAL_YIELD_DROPS_GRANT: when we yield a pill to an ally (we accept its
-- steal request, or we lose a dual hold), any grant we hold for that pill is
-- dropped. Without it the grant (STEAL_GRANT_TTL) outlives the yield: the
-- pool-6 row reads "KEEP [steal_granted by pN]" and we take the pill back.
--
-- ally_claim_tie_eta arena (arena1218x, 20261218_011819), pill #0:
--   * p0 got p1's grant at t=755, gave the pill back to p1 at t=914 (stq,
--     challenger_cheaper 39 < 44), and at t=916 its row still read KEEP
--     [steal_granted by p1]; it took the pill again at t=950.
--   * p1 got p0's grant at t=915, lost the dual hold at t=1002 (p0 23 <
--     p1 33.2), and with goal none its row read KEEP [steal_granted by p0]:
--     abandon, re-pick, abandon, every 5 ticks.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_steal_yield_drops_grant.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

_G.OBJECT_TANK     = _G.OBJECT_TANK or 1
_G.OBJECT_SHOT     = _G.OBJECT_SHOT or 2
_G.OBJECT_BUILDMAN = _G.OBJECT_BUILDMAN or 3
_G.OBJECT_HOSTILE  = _G.OBJECT_HOSTILE or 1

local C = require("constants")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

local saved_knob, saved_tie = C.STEAL_YIELD_DROPS_GRANT, C.ALLY_CLAIM_TIE_ETA
C.ALLY_CLAIM_TIE_ETA = true
C.ATTACK_CLAIM_SHARE = false

local AS = require("ally_state")
AS.init()
local G = require("goals")

-- One pill row (#0 at 126,110); ally `apn` claims it with `acost` / `asub`.
-- `state` carries over between calls so a yield and a grant persist.
local function sync(state, o)
  AS.init()
  AS.set_info(o.apn, o.tick, { goal = "attack_pill", target = "0", sub = o.asub,
                               cost = tostring(o.acost) })
  local row = { _p = 6, _id = 0, _mx = 126, _my = 110, cost = o.cost, tick = o.tick }
  state.tick = o.tick
  state.player_number = o.pn
  state.cost_cache = { ["6:0"] = row }
  if o.we_hold then
    state.goal = { kind = "attack_pill", target_id = 0, mx = 126, my = 110, substate = "plan_position" }
    state.broadcast_state_extra = { cost = tostring(math.floor(o.cost + 0.5)) }
  else
    state.goal = nil
    state.broadcast_state_extra = nil
  end
  G.sync_ally_claimed_rejects(state, { armour = 40, shells = 40, player_number = o.pn })
  return row
end

local function kept_on_grant(row)
  return row._reject ~= "ally_claimed"
    and (row._steal_reason or ""):find("steal_granted", 1, true) ~= nil
end

-- ── steal_note_yield itself ──────────────────────────────────────────────
print("steal_note_yield")
do
  C.STEAL_YIELD_DROPS_GRANT = true
  local st = { _steal_grants = { [0] = { by = 1, cost = 27, tick = 755 },
                                 [4] = { by = 1, cost = 50, tick = 755 } } }
  G.steal_note_yield(st, 0, 1, 914)
  check("yield recorded", st._steal_yielded[0] and st._steal_yielded[0].to == 1
        and st._steal_yielded[0].tick == 914)
  check("grant for that pill dropped", st._steal_grants[0] == nil)
  check("grant for another pill kept", st._steal_grants[4] ~= nil)
  C.STEAL_YIELD_DROPS_GRANT = false
  local st2 = { _steal_grants = { [0] = { by = 1, cost = 27, tick = 755 } } }
  G.steal_note_yield(st2, 0, 1, 914)
  check("knob off: yield recorded", st2._steal_yielded[0] and st2._steal_yielded[0].to == 1)
  check("knob off: grant kept", st2._steal_grants[0] ~= nil)
  local st3 = {}
  G.steal_note_yield(st3, 0, 1, 914)
  check("no grants table: no error", st3._steal_yielded[0] ~= nil and st3._steal_grants == nil)
end

-- ── p0, t=914..916: accepted p1's stq, still holds p1's t=755 grant ──────
print("arena p0 t=916: we gave the pill back to p1")
for _, on in ipairs({ true, false }) do
  C.STEAL_YIELD_DROPS_GRANT = on
  local st = { _steal_grants = { [0] = { by = 1, cost = 27, tick = 755 } } }
  G.steal_note_yield(st, 0, 1, 914)
  local row = sync(st, { tick = 916, pn = 0, apn = 1, asub = "approach", acost = 39, cost = 46.4 })
  if on then
    check("knob on: row not kept on the old grant", not kept_on_grant(row)
          and row._reject == "ally_claimed", row._steal_reason)
    check("knob on: p1 holds it", row._steal_reason == "they_hold (not meaningfully cheaper)",
          row._steal_reason)
  else
    check("knob off: row kept on the old grant (the bug)", kept_on_grant(row), row._steal_reason)
  end
end

-- ── p1, t=1002..1003: lost the dual hold, still holds p0's t=915 grant ───
print("arena p1 t=1002: dual hold lost to p0 (23 < 33.2)")
for _, on in ipairs({ true, false }) do
  C.STEAL_YIELD_DROPS_GRANT = on
  local st = { _steal_grants = { [0] = { by = 0, cost = 44, tick = 915 } } }
  local row = sync(st, { tick = 1002, pn = 1, apn = 0, asub = "approach", acost = 23,
                         cost = 33.2, we_hold = true })
  local ab = st._steal_abandon
  check((on and "knob on" or "knob off") .. ": dual hold abandons to p0",
        ab ~= nil and ab.to == 0 and row._reject == "ally_claimed", row._steal_reason)
  -- init.lua executes the abandon through steal_note_yield.
  st._steal_abandon = nil
  G.steal_note_yield(st, ab.pid, ab.to, 1002)
  local row2 = sync(st, { tick = 1003, pn = 1, apn = 0, asub = "approach", acost = 23, cost = 33.2 })
  if on then
    check("knob on: next replan does not re-pick on the grant", not kept_on_grant(row2)
          and row2._reject == "ally_claimed", row2._steal_reason)
  else
    check("knob off: next replan re-picks on the grant (the flip-flop)", kept_on_grant(row2),
          row2._steal_reason)
  end
end

C.STEAL_YIELD_DROPS_GRANT, C.ALLY_CLAIM_TIE_ETA = saved_knob, saved_tie
print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
