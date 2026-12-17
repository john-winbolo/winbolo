-- =========================================================================
-- test_ally_claim_tie_eta.lua -- standalone unit tests (2026-12-11) for
-- C.ALLY_CLAIM_TIE_ETA: two attack_pill claims on one pill with costs inside
-- the ALLY_CLAIMED_STEAL_FRAC band go to the bot with the shorter path to its
-- firing spot, not to the lower player number or the first claimer. The
-- player number decides only when both paths are equal. An engaged bot
-- (past approach) still keeps the pill first.
--
--   * pt2_claim.tie_keep / keep: band tie by path, then player number.
--   * goals.sync_ally_claimed_rejects, pool 6:
--       - g06 part 6, t=28049..28124, pill #9: bot3 (p3) against p2 in
--         charge. p2 is engaged, so bot3 yields whatever its path.
--       - synthetic challenger: equal costs, our path shorter -> we ask
--         (steal request with our path); knob off -> they_hold.
--       - synthetic dual hold: equal costs, the lower player number has the
--         longer path -> it abandons; knob off -> it keeps.
--   * goals.steal_tie_accept: the holder grants a band request with a
--     shorter path, refuses a longer one, and the stq carries the path.
--   * comms: stq with and without the path field.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_ally_claim_tie_eta.lua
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

local saved_knob = C.ALLY_CLAIM_TIE_ETA
C.ALLY_CLAIM_TIE_ETA = true
C.ATTACK_CLAIM_SHARE = false

local AS = require("ally_state")
AS.init()
local PC    = require("pt2_claim")
local G     = require("goals")
local comms = require("comms")

-- ── pt2_claim.tie_keep / keep ────────────────────────────────────────────
print("tie_keep / keep")
check("shorter path keeps (higher pn)", PC.tie_keep(10, 40, 3, 2) == true)
check("longer path yields (lower pn)", PC.tie_keep(40, 10, 2, 3) == false)
check("equal paths: lower pn keeps", PC.tie_keep(20, 20, 2, 3) == true)
check("equal paths: higher pn yields", PC.tie_keep(20, 20, 3, 2) == false)
check("unknown path: lower pn keeps", PC.tie_keep(nil, 20, 2, 3) == true)
check("keep: band uses the path", PC.keep(100, "approach", true, 100, "approach", true, 3, 2, 10, 40) == true)
check("keep: meaningfully cheaper still wins", PC.keep(100, "approach", true, 50, "approach", true, 3, 2, 10, 40) == false)
check("keep: engaged ally keeps", PC.keep(100, "approach", true, 100, "charge", true, 3, 2, 10, 40) == false)
C.ALLY_CLAIM_TIE_ETA = false
check("knob off: band goes to lower pn", PC.keep(100, "approach", true, 100, "approach", true, 3, 2, 10, 40) == false)
C.ALLY_CLAIM_TIE_ETA = true

-- ── sync_ally_claimed_rejects, pool 6 ────────────────────────────────────
-- One pill row (#9 at 129,122) priced `cost` with a firing spot `spot` away;
-- ally `apn` claims it with `acost` / `asub` / `aeta`.
local function run_sync(o)
  AS.init()
  local hash = { goal = "attack_pill", target = tostring(o.pid or 9), sub = o.asub,
                 cost = o.acost and tostring(o.acost) or nil,
                 eta = o.aeta and tostring(o.aeta) or nil }
  AS.set_info(o.apn, o.tick, hash)
  local row = { _p = 6, _id = o.pid or 9, _mx = 129, _my = 122, cost = o.cost,
                _spot = o.spot, _spot_mx = o.spot and 125 or nil, _spot_my = o.spot and 118 or nil,
                tick = o.tick }
  local state = { tick = o.tick, player_number = o.pn, cost_cache = { ["6:9"] = row } }
  if o.we_hold then
    state.goal = { kind = "attack_pill", target_id = o.pid or 9, mx = 129, my = 122, substate = o.our_sub or "approach" }
    state.broadcast_state_extra = { cost = tostring(o.our_bcost or math.floor(o.cost + 0.5)),
                                    eta = o.our_beta and tostring(o.our_beta) or nil }
  end
  G.sync_ally_claimed_rejects(state, { armour = 40, shells = 40, player_number = o.pn })
  return state, row
end

print("g06 part 6, pill #9: ally p2 engaged (charge)")
for _, c in ipairs({ { 28049, 173, 188.5 }, { 28051, 208, 188.5 }, { 28055, 208, 185.4 }, { 28124, 167, 172.3 } }) do
  local st, row = run_sync({ tick = c[1], pn = 3, apn = 2, asub = "charge", acost = c[2], aeta = 60,
                             cost = c[3], spot = 12 })
  check(string.format("t=%d ally %d vs ours %.1f: REJECT force_engaging", c[1], c[2], c[3]),
        row._reject == "ally_claimed" and (row._steal_reason or ""):find("force_engaging", 1, true) ~= nil
        and st._steal_req_pending == nil, row._steal_reason)
end

print("synthetic challenger: equal cost, our path shorter")
do
  local st, row = run_sync({ tick = 5081, pn = 3, apn = 2, asub = "approach", acost = 120, aeta = 80,
                             cost = 120, spot = 15 })
  local q = st._steal_req_pending and st._steal_req_pending[1]
  check("band + shorter path: steal request queued", q ~= nil and q.to == 2 and q.eta == 15, row._steal_reason)
  check("reason names the path", (row._steal_reason or ""):find("eta 15 < 80", 1, true) ~= nil, row._steal_reason)
  check("still yields until granted", row._reject == "ally_claimed", row._reject)
  -- stq on the wire carries our path.
  st._pool_competed_raw = { [6] = 200 }; st._pool_competed = { [6] = 200 }
  st._competed_winner = { kind = "attack_pill", id = 9, cost = 999 }
  G.steal_drain_requests(st)
  local out = st._steal_outbox and st._steal_outbox[1]
  check("stq carries the path", out == "/info stq 9 2 120 15", out)
end
do
  local st, row = run_sync({ tick = 5081, pn = 3, apn = 2, asub = "approach", acost = 120, aeta = 10,
                             cost = 120, spot = 15 })
  check("band + longer path: they_hold", st._steal_req_pending == nil
        and row._steal_reason == "they_hold (not meaningfully cheaper)", row._steal_reason)
end
do
  local st, row = run_sync({ tick = 5081, pn = 3, apn = 2, asub = "approach", acost = 120,
                             cost = 120, spot = 15 })
  check("band, ally path unknown: they_hold", st._steal_req_pending == nil
        and row._steal_reason == "they_hold (not meaningfully cheaper)", row._steal_reason)
end
print("ally_claim_tie_eta arena t=201: yielded lower pn, equal paths")
do
  -- p0 gave the pill to p1 (shorter path) at t=23. At t=201 both paths
  -- were 30 and p0 asked back on lower_id_keeps. Equal paths: no ask.
  local st, row = run_sync({ tick = 201, pn = 0, apn = 1, asub = "approach", acost = 52, aeta = 30,
                             cost = 48.5, spot = 30 })
  check("equal paths, lower pn: they_hold, no ask", st._steal_req_pending == nil
        and row._steal_reason == "they_hold (not meaningfully cheaper)", row._steal_reason)
  check("no lower_id_keeps re-ask", not (row._steal_reason or ""):find("lower_id", 1, true), row._steal_reason)
end
do
  local st, row = run_sync({ tick = 201, pn = 0, apn = 1, asub = "approach", acost = 52, aeta = 30,
                             cost = 48.5 })
  check("our path unknown, lower pn: they_hold, no ask", st._steal_req_pending == nil
        and row._steal_reason == "they_hold (not meaningfully cheaper)", row._steal_reason)
end
do
  local st, row = run_sync({ tick = 201, pn = 0, apn = 1, asub = "approach", acost = 52, aeta = 30,
                             cost = 48.5, spot = 26 })
  local q = st._steal_req_pending and st._steal_req_pending[1]
  check("shorter path, lower pn: still asks", q ~= nil and q.eta == 26, row._steal_reason)
end
C.ALLY_CLAIM_TIE_ETA = false
do
  local st, row = run_sync({ tick = 5081, pn = 3, apn = 2, asub = "approach", acost = 120, aeta = 80,
                             cost = 120, spot = 15 })
  check("knob off: they_hold", st._steal_req_pending == nil
        and row._steal_reason == "they_hold (not meaningfully cheaper)", row._steal_reason)
end
C.ALLY_CLAIM_TIE_ETA = true

print("synthetic dual hold: equal cost")
do
  local st, row = run_sync({ tick = 5081, pn = 2, apn = 3, asub = "approach", acost = 120, aeta = 15,
                             cost = 120, spot = 80, we_hold = true, our_beta = 80 })
  check("lower pn, longer path: abandons", row._reject == "ally_claimed" and st._steal_abandon ~= nil
        and st._steal_abandon.to == 3, row._steal_reason)
  check("reason names the path", (row._steal_reason or ""):find("eta 80 > 15", 1, true) ~= nil, row._steal_reason)
end
do
  local st, row = run_sync({ tick = 5081, pn = 3, apn = 2, asub = "approach", acost = 120, aeta = 80,
                             cost = 120, spot = 15, we_hold = true, our_beta = 15 })
  check("higher pn, shorter path: keeps", row._reject ~= "ally_claimed" and st._steal_abandon == nil, row._steal_reason)
end
do
  local st, row = run_sync({ tick = 5081, pn = 3, apn = 2, asub = "approach", acost = 120, aeta = 15,
                             cost = 120, spot = 15, we_hold = true, our_beta = 15 })
  check("equal paths: higher pn abandons", st._steal_abandon ~= nil, row._steal_reason)
end
do
  local st, row = run_sync({ tick = 5081, pn = 2, apn = 3, asub = "charge", acost = 120, aeta = 15,
                             cost = 120, spot = 80, we_hold = true, our_beta = 80 })
  check("ally engaged: we abandon (dual_hold engaged)", st._steal_abandon ~= nil
        and (row._steal_reason or ""):find("ally engaged", 1, true) ~= nil, row._steal_reason)
end
C.ALLY_CLAIM_TIE_ETA = false
do
  local st, row = run_sync({ tick = 5081, pn = 2, apn = 3, asub = "approach", acost = 120, aeta = 15,
                             cost = 120, spot = 80, we_hold = true, our_beta = 80 })
  check("knob off: lower pn keeps", st._steal_abandon == nil
        and row._steal_reason == "dual_hold steal_band: lower_id_keeps", row._steal_reason)
end
C.ALLY_CLAIM_TIE_ETA = true

-- ── holder side: steal_tie_accept ────────────────────────────────────────
print("holder reply")
check("band, challenger shorter: accept", G.steal_tie_accept(120, 80, 120, 15, 2, 3) == true)
check("band, challenger longer: refuse", G.steal_tie_accept(120, 15, 120, 80, 3, 2) == false)
check("band, equal path, challenger lower pn: refuse", G.steal_tie_accept(120, 15, 120, 15, 3, 2) == false)
check("band, equal path, challenger higher pn: refuse", G.steal_tie_accept(120, 15, 120, 15, 2, 3) == false)
check("we meaningfully cheaper: refuse", G.steal_tie_accept(100, 80, 120, 15, 2, 3) == false)
check("no challenger path: refuse", G.steal_tie_accept(120, 80, 120, nil, 2, 3) == false)
C.ALLY_CLAIM_TIE_ETA = false
check("knob off: refuse", G.steal_tie_accept(120, 80, 120, 15, 2, 3) == false)
C.ALLY_CLAIM_TIE_ETA = true

-- ── comms: stq field ─────────────────────────────────────────────────────
print("comms stq")
do
  local st = { tick = 1 }
  comms.process_message(3, "/info stq 9 2 120 15", 1, st)
  comms.process_message(3, "/info stq 9 2 120", 1, st)
  local a, b = st._steal_reqs_in and st._steal_reqs_in[1], st._steal_reqs_in and st._steal_reqs_in[2]
  check("stq with path", a and a.pid == 9 and a.to == 2 and a.cost == 120 and a.eta == 15)
  check("stq without path", b and b.cost == 120 and b.eta == nil)
end

print("claim_eta")
check("rounded spot cost", G.claim_eta({ _spot = 14.6, _spot_mx = 1 }) == 15)
check("no spot: nil", G.claim_eta({ _spot = 0 }) == nil)

C.ALLY_CLAIM_TIE_ETA = saved_knob
print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
