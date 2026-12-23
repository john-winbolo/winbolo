-- GATE: ticks=9000 bots=0 ai=yesfull gametype=open
-- GATE: log expect id=tie_to_shorter bot=0 tick=1..100 /STEAL_REPLY t=\d+ pill=#0 to=p1 sta \[challenger_shorter_path/
-- GATE: log expect id=near_granted bot=1 tick=1..100 /STEAL_GRANTED t=\d+ pill=#0 by=p0/
-- GATE: log forbid id=no_dual_hold bot=* /DECISION.*dual_hold/
--
-- ally_claim_tie_eta -- two allied bots want one neutral pill, their claim
-- costs are inside the ALLY_CLAIMED_STEAL_FRAC band, and the lower player
-- number is the farther bot (C.ALLY_CLAIM_TIE_ETA, HELM on, MAST / KEEL
-- off). Later hand-offs of the pill between them must not fight
-- (C.STEAL_YIELD_DROPS_GRANT, HELM on, MAST / KEEL off).
--
-- THE BUG. hvm1211 g06 bot3 t5081: two allies claimed one pill at about the
-- same cost. The tie went to the lower player number, the bot much farther
-- away. Andrew: "their costs were the same and bot3 is much closer".
--
-- THE ARENA. tests/scenario/maps/ally_claim_tie_eta.map
-- (tests/generate_pt2_maps.py, the open grass field 106..146). No base
-- (the script takes it off: a free base pulls a bot away). One neutral
-- pill at PILL, no other. Two bots on team 1 with the server brain (--brain), "noblitz" (a blitz lets
-- two allies join on one pill on purpose):
--   seat 0 (lower number) at FAR,  23.3 squares from the pill;
--   seat 1                at NEAR,  22 squares from the pill.
-- Both get 40 armour, 40 shells. The script moves them there at frame 4,
-- before either claims. Their claim costs land in the band (seat 0 58,
-- seat 1 56; band 10%) and their paths differ (eta 41 against 38). At
-- 7f727bdcb seat 0 keeps the pill on the lower number; with the knob seat
-- 1 asks with the shorter path (stq) and seat 0 grants it.
--
-- WHO TAKES THE PILL IN THE END is not the test. Seat 0 has nothing else
-- to do on this field, so it explores up to the pill while seat 1 builds
-- its shield wall 9 squares out; at brain t=754 seat 0 is cheaper (20
-- against 27) and asks for the pill fairly, and the two trade it on
-- cost. The arena used to need seat 1 as the owner, and failed on that
-- (arena1218x, 2026-12-18) with the tie decided right.
--
-- THE CHECKS (print2, brain ticks; 3,000 = 1 min):
--   tie_to_shorter: seat 0 grants the tie to seat 1 by the shorter path
--     (sta challenger_shorter_path) by brain t=100 (it does at t=23).
--   near_granted:   seat 1 gets that grant by brain t=100.
--   no_dual_hold:   no "dual_hold" claim fight on either bot. Every hand-off
--     here is an ask and a grant. With STEAL_YIELD_DROPS_GRANT off, seat 0
--     kept seat 1's t=755 grant after it gave the pill back at t=914,
--     took it again at t=950, and seat 1 then lost a dual hold and
--     re-picked on its own grant every 5 ticks (41 dual_hold lines).
--
-- Clock: game.tick() counts 100 a second.
--
-- PASS (test-only numbers): a seat of team 1 owns the pill within END_TICK
-- (88 s), and the three checks hold. The log names the seat that shot the
-- pill dead ("ACT pill shot dead") and the owner ("ACT_RESULT").
-- 2026-12-11; pass rule changed 2026-12-18.

local TOKENS = "noblitz"
local P_FAR, P_NEAR = 0, 1
local PILL = { 126, 110 }
local FAR = { 122, 133 }
local NEAR = { 126, 132 }
local END_TICK = 8800

local frame = 0
local placed = false
local decided = false
local pill_n = nil
local killed_by = nil

function on_setup(g)
  for n = 1, g.num_pills() do
    if g.pill(n) then g.remove_pill(n) end
  end
  for i = 1, g.num_bases() do
    if g.base(i) then g.remove_base(i) end
  end
  local n, code = g.add_pill(PILL[1], PILL[2], game.NEUTRAL, 15)
  if not n then g.log("ACT add_pill refused: " .. tostring(code)) end
  pill_n = n
  g.spawn_bot{ slot = P_FAR, name = "FarLow", team = 1, init = g.init_tokens(TOKENS) }
  g.spawn_bot{ slot = P_NEAR, name = "NearHigh", team = 1, init = g.init_tokens(TOKENS) }
end

function on_choose_start(g, p) return 1 end

function on_pill_killed(n, by, scripted)
  if n ~= pill_n or killed_by then return end
  killed_by = by
  game.log(string.format("ACT pill shot dead by seat %s tick %d", tostring(by), game.tick()))
end

local function summary(owner)
  return string.format("owner=%s shot_dead_by=%s", tostring(owner), tostring(killed_by))
end

function on_tick(g, tick)
  frame = frame + 1
  if decided then return end
  if not placed then
    if frame < 4 or not (g.tank(P_FAR) and g.tank(P_NEAR)) then return end
    g.teleport(P_FAR, FAR[1], FAR[2], 0); g.set_speed(P_FAR, 0)
    g.teleport(P_NEAR, NEAR[1], NEAR[2], 0); g.set_speed(P_NEAR, 0)
    for _, p in ipairs({ P_FAR, P_NEAR }) do
      g.set_stocks(p, { armour = 40, shells = 40 })
    end
    placed = true
    g.log(string.format("ACT placed tick %d far=(%d,%d) near=(%d,%d) pill=(%d,%d)",
      tick, FAR[1], FAR[2], NEAR[1], NEAR[2], PILL[1], PILL[2]))
    return
  end
  local p = pill_n and g.pill(pill_n)
  local owner = p and p.owner
  if owner == P_NEAR or owner == P_FAR then
    decided = true
    g.log("ACT_RESULT " .. summary(owner) .. " tick " .. tick)
    verdict(true, summary(owner))
  elseif tick >= END_TICK then
    decided = true
    g.log("ACT_RESULT " .. summary(owner) .. " tick " .. tick)
    verdict(false, "nobody took the pill; " .. summary(owner))
  end
end
