-- GATE: ticks=6000 bots=0 ai=yesfull gametype=open
-- GATE: print2=ENGINE_DUMP\st=
-- ex20_p1_dodge_off -- C.BUILDER_OUT_DODGE (2026-12-11), knob OFF.
-- Re-sim every 5 ticks over 100 (the HELM tier rows and horizon), the old re-sim: cfg=BUILDER_OUT_DODGE=false, BUILDER_OUT_RESIM_EVERY=5.
-- The case: copy of p1_builder_out_under_pill_fire: our builder out while hostile pill #1 shoots the tank; the re-sim saw the hit 49 ticks ahead and he died.
-- DODGE VERDICT: PASS when our builder dies (the old re-sim cannot save him; this arena shows the bug).
-- DODGE_RESULT logs the builder deaths and the first one's game tick.
-- The arena's own verdict below still runs and is logged; the dodge
-- verdict decides.
--
--
-- ex20_p1_f5 (copy of p1_builder_out_under_pill_fire, builder-out sim every 25 ticks, horizon 100) -- C.BUILDER_HOLD_UNDER_PILL_FIRE (proposal
-- P1, Andrew 2026-12-10): the builder stays in the tank while a hostile pill
-- fires at the tank (HELM: plain defaults, the knob on).
--
-- Before the knob (849dfc487) the only fire check on a send was certain
-- death (a shell already in the air). In this arena the bot sent its builder
-- to a tree at game 1218 and to a road repair at game 5228 while the pill
-- shot the tank; both builders died to the pill (killer 255, neutral).
--
-- Layout (bsv2_shield_e_angry's map, open grass 92..160): our base (the pad)
-- at (102,131) kept full; a forest patch of 8 squares at (104-106,127-129);
-- the tank spawns at (112,134) on a one-square pond, filled with grass once
-- the tank has driven off. Stocks: 40 armour, 2 shells, 8 trees, 0 mines.
-- The base gives 1 armour a give (base_armour_give 1), so the refuel is long.
--   pill #1 (99,131): neutral, 15 armour (full), angry from the start
--                     (set_pill_speed 6 and a seen hit every half second).
--                     It fires at the tank whenever the tank is within 8.
--   pill #2 (104,133): ours, 6 armour: a repair job for the builder.
-- No other tank: the keep-out and the trip race have nothing to do.
--
-- Log lines: P1 pos (tank square), P1 lgm (builder state and square),
-- P1 shot (a new shell at pill #1's square: a pill shot), P1_LGM_DIED,
-- P1_TANK_DIED, P1_RESULT.
--
-- PASS (WANT "hold", knob on): no builder died to pill #1.
-- PASS (WANT "old", knob off, the _off arena): always; P1_RESULT counts the
-- deaths.
--
-- Clock: game.tick() counts 100 a second and goes up by 2 a frame.

local TOKENS = "cfg=BUILDER_OUT_RESIM_HORIZON=100;cfg=BENCH_ROW_OVERRIDE=p0+1:bo_resim_iv=5;cfg=BUILDER_OUT_DODGE=false;cfg=BUILDER_OUT_RESIM_EVERY=5"
local WANT   = "hold"          -- "hold" or "old"
local p0 = 0
local PILL = { 99, 131 }
local FRIEND = { 104, 133, 6 }
local FORESTS = { { 104, 127 }, { 105, 127 }, { 104, 128 }, { 105, 128 }, { 106, 128 },
                  { 104, 129 }, { 105, 129 }, { 106, 129 } }
local SPAWN = { 112, 134 }
local ARMOUR0, SHELLS0, TREES0 = 40, 2, 8

local A = { pill_n = nil, friend_n = nil, stocked = false, filled = false, next_stock = 300,
            flip = 0, next_angry = 0, angry_low = false, lgm_dead = 0, lgm_dead_pill = 0,
            tank_dead = 0, out_ticks = 0, shots = 0, pos = nil, lgm = nil, near = false }

function on_setup(g)
  g.set_rule("base_armour_give", 1)
  local n, code = g.add_pill(PILL[1], PILL[2], game.NEUTRAL, 15)
  if not n then g.log("P1 add_pill refused: " .. tostring(code)) end
  A.pill_n = n
  local fn, fcode = g.add_pill(FRIEND[1], FRIEND[2], p0, FRIEND[3])
  if not fn then g.log("P1 add_pill (ours) refused: " .. tostring(fcode)) end
  A.friend_n = fn
  for _, f in ipairs(FORESTS) do g.set_tile(f[1], f[2], g.TERRAIN.forest) end
  for i = 1, g.num_bases() do
    if g.base(i) then
      g.set_base_owner(i, p0)
      g.set_base_stock(i, 90, 90, 90)
    end
  end
  local t = { slot = p0, name = "HELM", team = 0 }
  if TOKENS ~= "" then t.init = g.init_tokens(TOKENS) end
  g.spawn_bot(t)
  g.log(string.format("P1 setup %s hostile pill #%s (%d,%d) armour 15; our pill #%s (%d,%d) armour %d; want=%s",
    GATE_NAME or "?", tostring(n), PILL[1], PILL[2], tostring(fn), FRIEND[1], FRIEND[2], FRIEND[3], WANT))
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if p ~= p0 then return end
  A.lgm_dead = A.lgm_dead + 1
  if killer == game.NEUTRAL or killer == 255 then A.lgm_dead_pill = A.lgm_dead_pill + 1 end
  g.log(string.format("P1_LGM_DIED t=%d at (%d,%d) killer=%s", g.tick(), mx, my, tostring(killer)))
end

function on_tank_killed(g, victim, killer, cause, scripted)
  if victim ~= p0 then return end
  A.tank_dead = A.tank_dead + 1
  g.log(string.format("P1_TANK_DIED t=%d cause=%s", g.tick(), tostring(cause)))
end

function on_tick(g, tick)
  local t = g.tank(p0)
  if not A.stocked and t and not t.dead then
    A.stocked = true
    g.set_stocks(p0, { armour = ARMOUR0, shells = SHELLS0, trees = TREES0, mines = 0 })
    return
  end
  if not A.filled and t and not t.boat and (t.mx ~= SPAWN[1] or t.my ~= SPAWN[2]) then
    A.filled = true
    g.set_tile(SPAWN[1], SPAWN[2], g.TERRAIN.grass)
  end
  if tick >= A.next_stock then
    A.next_stock = tick + 300
    A.flip = 1 - A.flip
    for i = 1, g.num_bases() do
      if g.base(i) then g.set_base_stock(i, 90, 90, 90 - A.flip) end
    end
  end
  -- The angry pill: shortest interval and a hit the bot sees (armour 15 ->
  -- 14) every half second, put back in between.
  if A.pill_n and tick >= A.next_angry then
    A.next_angry = tick + 50
    A.angry_low = not A.angry_low
    g.set_pill_armour(A.pill_n, A.angry_low and 14 or 15)
    g.set_pill_speed(A.pill_n, 6)
  end
  if t and not t.dead then
    local k = t.mx * 256 + t.my
    if k ~= A.pos then
      A.pos = k
      g.log(string.format("P1 pos t=%d (%d,%d) arm=%d", tick, t.mx, t.my, t.armour))
    end
  end
  local b = g.builder(p0)
  if b then
    local k = string.format("%s (%d,%d)", tostring(b.state), b.mx or -1, b.my or -1)
    if k ~= A.lgm then
      A.lgm = k
      g.log(string.format("P1 lgm t=%d %s job=%s", tick, k, tostring(b.job)))
    end
    if b.state ~= "in_tank" and b.state ~= "parachuting" then A.out_ticks = A.out_ticks + 2 end
  end
  local px, py = PILL[1] * 256 + 128, PILL[2] * 256 + 128
  local near = false
  for _, sh in ipairs(g.shells() or {}) do
    if math.abs(sh.wx - px) < 200 and math.abs(sh.wy - py) < 200 then near = true end
  end
  if near and not A.near then
    A.shots = A.shots + 1
    g.log(string.format("P1 shot t=%d tank=(%s,%s) lgm=%s", tick, tostring(t and t.mx), tostring(t and t.my),
      tostring(A.lgm)))
  end
  A.near = near
end

VERDICT_CHECK = function(g)
  local s = string.format("lgm_dead=%d (pill %d) tank_dead=%d shots=%d out=%d",
    A.lgm_dead, A.lgm_dead_pill, A.tank_dead, A.shots, A.out_ticks)
  g.log("P1_RESULT " .. s)
  if WANT == "hold" then
    if A.lgm_dead_pill > 0 then return false, "builder died to the pill; " .. s end
    return true, s
  end
  return true, s
end

-- C.BUILDER_OUT_DODGE verdict (see the header).
local DODGE = { dead = 0, first = nil }
local dodge_on_lgm_died = on_lgm_died
function on_lgm_died(g, p, killer, mx, my, scripted)
  if p == 0 and not scripted then
    DODGE.dead = DODGE.dead + 1
    DODGE.first = DODGE.first or g.tick()
  end
  if dodge_on_lgm_died then return dodge_on_lgm_died(g, p, killer, mx, my, scripted) end
end
local dodge_verdict = VERDICT_CHECK
VERDICT_CHECK = function(g)
  local ok, why = true, ""
  if dodge_verdict then ok, why = dodge_verdict(g) end
  local s = string.format("DODGE_RESULT %s builder_deaths=%d first=%s arena=%s (%s)",
    GATE_NAME or "?", DODGE.dead, tostring(DODGE.first), tostring(ok), tostring(why))
  g.log(s)
  local want_dead = true
  if want_dead then
    if DODGE.dead == 0 then return false, "builder lived (the old re-sim was meant to lose him); " .. s end
    return true, s
  end
  if DODGE.dead > 0 then return false, "builder died; " .. s end
  return true, s
end
