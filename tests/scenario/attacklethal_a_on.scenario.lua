-- attacklethal_a_on -- ATTACK_TANK_PILL_LETHAL=true, ATTACK_TANK_PILL_LETHAL_SEEN_RATE=true: the fight is rejected (pill_lethal, own armour loss rate) and the bot leaves the pill's range alive.
-- REFIT video test (2026-12-12): the g13 Oil Rig case (debug session
-- 20261212_113145_1_g13_oil_helmloss_part9of21, bot 1 Sonny, brain ticks
-- 41,447-41,548): armour 30 inside an angry enemy pill's range, an enemy
-- tank 5 squares away in clear line. The LOS fast-engage price beat
-- take_cover each re-plan; the pill killed the bot (shell_pill).
-- Generator: D:/Development/gh_util_tests/work/atl1/gen.py (map: gen_map.py).
-- GATE: ticks=4000 bots=0 ai=yesfull gametype=open
-- GATE: skip=video arena (knob on/off pair), not a gate test; run alone with --only attacklethal_a_on --run-skipped
--
-- THE GROUND (open grass 100..152 x 116..136, no recenter):
--   our base (146,126); the tanks spawn in ponds (148,120) and (148,132),
--   then both are moved and the ponds filled.
--   enemy pill (120,126), owner seat ENEMY (an idle bot, team 1).
--   HELM tank moved to (127,128): 7.3 squares from the pill (range 8),
--   so one square east is out of range. Armour 30, 40 shells.
--   enemy tank (idle) moved to (120,128): 7 squares west of HELM in
--   clear line, 2 squares from its pill.
--   The pill is calm until HELM fires its first shell (the fight is on).
--   From then on its engine reload is held at 12 ticks (an angry pill),
--   but its armour never drops, so the brain's anger proxy stays calm:
--   as in the case, where an ally out of view had angered the pill
--   (here_pill_at 7, hits every ~22 engine ticks).
-- WANT "bug": HELM dies to the pill inside its range.
-- WANT "fix": HELM leaves the pill's range alive and is alive 400 ticks
-- later. Before the first shell nothing is judged.

local TOKENS = "cfg=ATTACK_TANK_PILL_LETHAL=true;cfg=ATTACK_TANK_PILL_LETHAL_SEEN_RATE=true"
local WANT = "fix"
local p0, ENEMY = 0, 1
local PONDS = { { 148, 120 }, { 148, 132 } }
local OUR_BASE = { 146, 126 }
local PILL = { 120, 126 }
local HELM_AT = { 127, 128 }
local ANGRY = 12
local FOE_AT = { 120, 128 }
local RANGE2 = 64

local A = { spawned = false, setup = nil, fired = nil, drops = 0, pill = nil, dead = nil,
            cause = nil, out = nil, foe_dead = nil, decided = nil, next_trace = 0 }

function on_setup(g)
  for i = 1, g.num_bases() do
    local b = g.base(i)
    if b and b.x == OUR_BASE[1] and b.y == OUR_BASE[2] then
      g.set_base_owner(i, p0)
      g.set_base_stock(i, 90, 90, 90)
    end
  end
  local t = { slot = p0, name = "HELM", team = 0, start = 1 }
  if TOKENS ~= "" then t.init = g.init_tokens(TOKENS) end
  g.spawn_bot(t)
  g.spawn_bot{ slot = ENEMY, name = "Foe", brain = "idle", team = 1, start = 2 }
  g.log(string.format("ATL_ARENA %s want=%s tokens=%s pill=(%d,%d) helm=(%d,%d) foe=(%d,%d)",
    GATE_NAME or "?", WANT, TOKENS, PILL[1], PILL[2], HELM_AT[1], HELM_AT[2], FOE_AT[1], FOE_AT[2]))
end

function on_choose_start(g, p)
  if p == p0 then return 1 end
  if p == ENEMY then return 2 end
  return nil
end

function on_tank_killed(g, victim, killer, cause, scripted)
  if victim == p0 and A.setup and not A.dead then
    A.dead = g.tick(); A.cause = tostring(cause)
    g.log(string.format("ATL_TANK died t=%d cause=%s", A.dead, A.cause))
  elseif victim == ENEMY and A.setup and not A.foe_dead then
    A.foe_dead = g.tick()
    g.log(string.format("ATL_FOE died t=%d cause=%s", A.foe_dead, tostring(cause)))
  end
end

local function pill_d2(t)
  local dx, dy = t.mx - PILL[1], t.my - PILL[2]
  return dx * dx + dy * dy
end

function on_tick(g, tick)
  local t, f = g.tank(p0), g.tank(ENEMY)
  if not A.setup then
    if tick >= 20 and t and f and not t.dead and not f.dead then
      A.setup = tick
      g.teleport(p0, HELM_AT[1], HELM_AT[2])
      g.teleport(ENEMY, FOE_AT[1], FOE_AT[2])
      for _, q in ipairs(PONDS) do g.set_tile(q[1], q[2], g.TERRAIN.grass) end
      g.set_stocks(p0, { armour = 30, shells = 40, trees = 0, mines = 0 })
      local n, code = g.add_pill(PILL[1], PILL[2], ENEMY, 15)
      if not n then g.log("ATL add pill refused: " .. tostring(code)) end
      A.pill = n
      g.log(string.format("ATL setup t=%d pill #%s", tick, tostring(n)))
    end
    return
  end
  if not A.fired and t and not t.dead and (t.shells or 40) < 40 then
    A.fired = tick
    g.log(string.format("ATL HELM first shell t=%d at (%d,%d) armour %s", tick, t.mx, t.my, tostring(t.armour)))
  end
  if A.pill and A.fired then
    local p = g.pill(A.pill)
    if p and (p.armour or 0) > 0 and p.speed ~= ANGRY then
      g.set_pill_speed(A.pill, ANGRY)
      if A.drops == 0 then
        g.log(string.format("ATL pill #%d angered t=%d speed %d (armour unchanged)", A.pill, tick, ANGRY))
      end
      A.drops = A.drops + 1
    end
  end
  if t and not t.dead and not A.dead and not A.out and A.fired and pill_d2(t) > RANGE2 then
    A.out = tick
    g.log(string.format("ATL HELM out of pill range t=%d at (%d,%d) armour %s", tick, t.mx, t.my, tostring(t.armour)))
  end
  if t and tick >= A.next_trace then
    A.next_trace = tick + 100
    g.log(string.format("ATL trace t=%d helm (%d,%d) dead=%s arm=%s sh=%s foe=%s pill=%s",
      tick, t.mx, t.my, tostring(t.dead), tostring(t.armour), tostring(t.shells),
      tostring(f and f.armour), tostring(A.pill and g.pill(A.pill) and g.pill(A.pill).armour)))
  end
  if A.decided then return end
  if WANT == "bug" then
    if A.dead and not A.foe_dead and not A.out then
      A.decided = { true, string.format("HELM died t=%d (%s) inside the pill's range", A.dead, A.cause) }
    elseif A.dead or A.foe_dead or (A.out and tick >= A.out + 200) then
      A.decided = { false, string.format("dead=%s foe_dead=%s out=%s", tostring(A.dead), tostring(A.foe_dead), tostring(A.out)) }
    end
  else
    if A.dead then
      A.decided = { false, string.format("HELM died t=%d (%s), out of range %s", A.dead, A.cause, tostring(A.out)) }
    elseif A.out and tick >= A.out + 400 then
      A.decided = { true, string.format("HELM left the pill's range t=%d and is alive at t=%d", A.out, tick) }
    end
  end
  if A.decided then
    g.log("ATL_RESULT " .. (GATE_NAME or "?") .. " " .. (A.decided[1] and "pass: " or "fail: ") .. A.decided[2])
  end
end

VERDICT_CHECK = function(g)
  if A.decided then return A.decided[1], A.decided[2] end
  return false, string.format("round over undecided: dead=%s out=%s foe_dead=%s",
    tostring(A.dead), tostring(A.out), tostring(A.foe_dead))
end
