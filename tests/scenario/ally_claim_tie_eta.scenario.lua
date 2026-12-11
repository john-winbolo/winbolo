-- GATE: ticks=9000 bots=0 ai=yesfull gametype=open
--
-- ally_claim_tie_eta -- two allied bots want one neutral pill, their claim
-- costs are inside the ALLY_CLAIMED_STEAL_FRAC band, and the lower player
-- number is the farther bot (C.ALLY_CLAIM_TIE_ETA, HELM on, MAST / KEEL
-- off).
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
-- Clock: game.tick() counts 100 a second.
--
-- PASS (test-only numbers): the pill becomes seat 1's (the closer bot)
-- within END_TICK (88 s). The log names the seat that shot the pill dead
-- ("ACT pill shot dead") and the first owner ("ACT_RESULT").
-- 2026-12-11.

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
    verdict(owner == P_NEAR, summary(owner))
  elseif tick >= END_TICK then
    decided = true
    g.log("ACT_RESULT " .. summary(owner) .. " tick " .. tick)
    verdict(false, "nobody took the pill; " .. summary(owner))
  end
end
