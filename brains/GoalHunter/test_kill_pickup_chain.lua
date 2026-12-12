-- =========================================================================
-- test_kill_pickup_chain.lua — standalone unit tests for the chain pickup
-- claim (knob C.KILL_PICKUP_CLAIM_CHAIN, 2026-12-01 bug fix): a double take
-- claims every dead pill of its chain, not only the pill it aimed at.
--   * pt2_claim.note_chain / chain_partners — the chain we sent is kept
--   * attack.mark_kill_pickup               — the claim gets the chain
--   * goals.kill_pickup_kg                  — sender lists both ids
--   * goals.collect_kill_claimed            — receiver claims each id; the
--                                             old single-id kg still works
--   * goals.kill_pickup_rank                — kc compare on the first id
--   * goals.kill_pickup_advance             — first pill picked up -> next
-- No engine: allies are fed straight into ally_state.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_kill_pickup_chain.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C  = require("constants")
local AS = require("ally_state")
local G  = require("goals")
local A  = require("attack")
local PC = require("pt2_claim")
local U  = require("util")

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

local DEFAULT = C.KILL_PICKUP_CLAIM_CHAIN
local NOW = 4245
C.KILL_PICKUP_PAIR_MIN_SQUAD = 0   -- no blitz count: not what this tests

-- The recorded game: pills 3 and 5, a double take by p1.
local function world_both_dead()
  return { pills = {
    [3] = { mx = 139, my = 124, health = 0, owner = "neutral" },
    [5] = { mx = 139, my = 128, health = 0, owner = "neutral" },
    [4] = { mx = 120, my = 120, health = 8, owner = "hostile" },
  } }
end

-- ── 1. the chain we sent is kept while the take is on ───────────────────
print("pt2_claim.note_chain / chain_partners")
C.KILL_PICKUP_CLAIM_CHAIN = true
local st = { player_number = 1, tick = NOW,
             goal = { kind = "attack_pill", target_id = 3, mx = 139, my = 124 } }
PC.note_chain(st, "3 5")
local ch = PC.chain_partners(st, 3)
check("sent '3 5' -> partners of 3 = {5}", ch and #ch == 1 and ch[1] == 5, ch and table.concat(ch, ","))
ch = PC.chain_partners(st, 5)
check("partners of 5 = {3}", ch and #ch == 1 and ch[1] == 3, ch and table.concat(ch, ","))
check("pill not in the chain -> nil", PC.chain_partners(st, 4) == nil)
PC.note_chain(st, nil)   -- pill 5 died: payload empty, goal still on 3
check("payload empty, goal still attack_pill on 3 -> chain kept", st._pch_chain ~= nil)
do
  local st2 = { goal = { kind = "capture_pill", target_id = 3 }, _pch_chain = st._pch_chain }
  PC.note_chain(st2, nil)
  check("goal moved on -> chain dropped", st2._pch_chain == nil)
  -- decode memo not changed by note_chain
  local t, set = PC.decode("3 5")
  check("decode memo still has pill 5", t == 3 and set and set[5] == true)
end

-- ── 2. mark_kill_pickup records the chain ───────────────────────────────
print("attack.mark_kill_pickup chain")
A.mark_kill_pickup(st, 3, 139, 124, NOW)
local kp = st.kill_pickup
check("claim on 3 carries chain {5}", kp and kp.id == 3 and kp.chain and kp.chain[1] == 5,
      kp and kp.chain and table.concat(kp.chain, ","))
do
  C.KILL_PICKUP_CLAIM_CHAIN = false
  local s3 = { player_number = 1, tick = NOW, goal = st.goal, _pch_chain = st._pch_chain }
  A.mark_kill_pickup(s3, 3, 139, 124, NOW)
  check("knob off (MAST) -> no chain on the claim", s3.kill_pickup and s3.kill_pickup.chain == nil)
  C.KILL_PICKUP_CLAIM_CHAIN = true
  local s4 = { player_number = 1, tick = NOW, goal = { kind = "attack_pill", target_id = 9 } }
  A.mark_kill_pickup(s4, 9, 10, 10, NOW)
  check("single take (no chain sent) -> no chain", s4.kill_pickup and s4.kill_pickup.chain == nil)
end

-- ── 3. sender: kg lists both ids ────────────────────────────────────────
print("goals.kill_pickup_kg (sender)")
local W = world_both_dead()
check("both dead -> kg '3,5'", G.kill_pickup_kg(W, kp) == "3,5", G.kill_pickup_kg(W, kp))
W.pills[5].in_tank = true
check("pill 5 picked up -> kg '3'", G.kill_pickup_kg(W, kp) == "3", G.kill_pickup_kg(W, kp))
W.pills[5].in_tank = nil
W.pills[5].health = 4
check("pill 5 alive again -> kg '3'", G.kill_pickup_kg(W, kp) == "3", G.kill_pickup_kg(W, kp))
W.pills[5].health = 0
C.KILL_PICKUP_CLAIM_CHAIN = false
check("knob off -> kg '3' (old form)", G.kill_pickup_kg(W, kp) == "3", G.kill_pickup_kg(W, kp))
C.KILL_PICKUP_CLAIM_CHAIN = true

-- ── 4. receiver: both pills kill_claimed; single id still works ─────────
print("goals.collect_kill_claimed (receiver)")
local function rx(kg, world)
  AS.init()
  AS.set_info(1, NOW, { kg = kg, kc = "40" })
  local me = { tick = NOW }
  G.collect_kill_claimed(me, world or world_both_dead(), { player_number = 0 }, NOW)
  return me._kill_claimed
end
local kc = rx("3,5")
check("kg '3,5' -> pill 3 claimed", kc[U.mkey(139, 124)] == 3, kc[U.mkey(139, 124)])
check("kg '3,5' -> pill 5 claimed", kc[U.mkey(139, 128)] == 5, kc[U.mkey(139, 128)])
do
  local r = G.filter_capture_pill({ mx = 139, my = 128, id = 5, health = 0 }, { _kill_claimed = kc })
  check("filter_capture_pill rejects pill 5 with kill_claimed", r and r.reason == "kill_claimed",
        r and r.reason)
end
kc = rx("3")
check("old single-id kg '3' -> pill 3 claimed", kc[U.mkey(139, 124)] == 3, kc[U.mkey(139, 124)])
check("old single-id kg '3' -> pill 5 not claimed", kc[U.mkey(139, 128)] == nil)
kc = rx("3,4")
check("live pill in the list (4) is not claimed", kc[U.mkey(120, 120)] == nil)
check("... the dead one still is", kc[U.mkey(139, 124)] == 3)
do
  local w = world_both_dead(); w.pills[3].in_tank = true
  kc = rx("3,5", w)
  check("first pill picked up -> only 5 claimed",
        kc[U.mkey(139, 124)] == nil and kc[U.mkey(139, 128)] == 5)
end

-- ── 5. kill_pickup_rank reads kc for the FIRST id only ──────────────────
print("goals.kill_pickup_rank with a list kg")
do
  AS.init()
  AS.set_info(1, NOW, { kg = "3,5", kc = "10" })
  local r = G.kill_pickup_rank({}, { id = 3 }, 50, 0, NOW)
  check("ally kg '3,5' kc 10 beats our 50 on pill 3 -> rank 2", r == 2, r)
  r = G.kill_pickup_rank({}, { id = 5 }, 50, 0, NOW)
  check("ally kg '3,5': kc is not for pill 5 -> rank 1", r == 1, r)
  AS.set_info(1, NOW, { kg = "3", kc = "10" })
  r = G.kill_pickup_rank({}, { id = 3 }, 50, 0, NOW)
  check("old single-id kg '3' still ranks -> rank 2", r == 2, r)
end

-- ── 6. advance: first pill picked up -> claim moves to the chain pill ───
print("goals.kill_pickup_advance")
do
  local w = world_both_dead(); w.pills[3].in_tank = true
  local k = { id = 3, mx = 139, my = 124, kill_tick = NOW, created_tick = NOW - 40,
              chain = { 5 }, _grabbing = true }
  local p = G.kill_pickup_advance(w, k, NOW + 30)
  check("moves to pill 5", p == w.pills[5] and k.id == 5 and k.mx == 139 and k.my == 128, k.id)
  check("keeps created_tick, fresh kill_tick", k.created_tick == NOW - 40 and k.kill_tick == NOW + 30)
  check("chain now empty -> next advance gives nil", G.kill_pickup_advance(w, k, NOW + 31) == nil)
  local k2 = { id = 3, kill_tick = NOW, created_tick = NOW, chain = { 5 } }
  w.pills[5].in_tank = true
  check("chain pill also picked up -> nil", G.kill_pickup_advance(w, k2, NOW + 30) == nil)
  C.KILL_PICKUP_CLAIM_CHAIN = false
  local k3 = { id = 3, kill_tick = NOW, created_tick = NOW, chain = { 5 } }
  check("knob off -> nil", G.kill_pickup_advance(world_both_dead(), k3, NOW + 30) == nil)
  C.KILL_PICKUP_CLAIM_CHAIN = true
end

C.KILL_PICKUP_CLAIM_CHAIN = DEFAULT
check("default knob is true", C.KILL_PICKUP_CLAIM_CHAIN == true, C.KILL_PICKUP_CLAIM_CHAIN)
check("PRESETS.mast pins the knob to false",
      C.PRESETS and C.PRESETS.mast and C.PRESETS.mast.KILL_PICKUP_CLAIM_CHAIN == false)

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
