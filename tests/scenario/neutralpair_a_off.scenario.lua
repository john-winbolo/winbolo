-- neutralpair_a_off -- the four knobs as MAST (NEUTRAL_PAIR_TAKE, PT2_DBL_CROSS_AT_STANDOFF, NEUTRAL_FACTOR_ANYWHERE, PT2_DBL_CAN_WIN_EXCLUDE all false; the code before the fixes): the bot drives to the enemy base and leaves the neutral pair.
-- REFIT video test (2026-12-12): the g13 Oil Rig case (debug session
-- 20261212_113145_1_g13_oil_helmloss_part9of21, bot 1 Sonny, brain tick
-- ~40,872): an adjacent NEUTRAL pill pair in the middle, an enemy base 7
-- squares north of it, two of our pills beside that base. The bot drove on
-- to the enemy base and never took the pair.
-- Generator: D:/Development/gh_util_tests/work/np1/gen.py (map: gen_map.py).
-- GATE: ticks=12000 bots=0 ai=yesfull gametype=open
-- GATE: skip=video arena (knob on/off pair), not a gate test; run alone with --only neutralpair_a_off --run-skipped
--
-- THE GROUND (open grass 100..152 x 116..136, no recenter):
--   our base (134,129); the tank spawns in a pond at (148,122) (filled once
--   it drives off) with 40 armour, 40 shells, 17 trees (g13: 40/40/17).
--   enemy base (127,118), owner seat ENEMY (nobody plays it), armour 30.
--   enemy pill (124,119), 15 armour: covers the enemy base (g13 pill #2).
--   our pills (132,119) and (132,117) (g13 pills #1 and #11).
--   NEUTRAL pills (126,125) armour 13 and (127,125) armour 15 (g13 #12/#13).
-- WANT "bug": the enemy base is shot before either neutral pill is taken.
-- WANT "fix": a neutral pill is taken (shot to 0 / ours) before the enemy
-- base loses armour.

local TOKENS = "cfg=NEUTRAL_PAIR_TAKE=false;cfg=PT2_DBL_CROSS_AT_STANDOFF=false;cfg=NEUTRAL_FACTOR_ANYWHERE=false;cfg=PT2_DBL_CAN_WIN_EXCLUDE=false"
local WANT = "bug"
local p0, ENEMY = 0, 1
local SPAWN = { 148, 122 }
local OUR_BASE = { 134, 129 }
local ENEMY_BASE = { 127, 118 }
local ENEMY_PILL = { 124, 119, 15 }
local OUR_PILLS = { { 132, 119 }, { 132, 117 } }
local PAIR = { { 126, 125, 13 }, { 127, 125, 15 } }
local PERIOD = 300

local A = { filled = false, stocked = false, pair = {}, eb = nil, eb_arm0 = nil,
            eb_hit = nil, pair_hit = nil, pair_dead = nil, decided = nil,
            next_stock = PERIOD, flip = 0, next_trace = 0, tank_dead = 0,
            pair_hits = 0, base_hits = 0 }

local function at(b, xy) return b.x == xy[1] and b.y == xy[2] end

function on_setup(g)
  for i = 1, g.num_bases() do
    local b = g.base(i)
    if b then
      if at(b, ENEMY_BASE) then
        A.eb = i
        g.set_base_owner(i, ENEMY)
        g.set_base_stock(i, 30, 0, 90)
      elseif at(b, OUR_BASE) then
        g.set_base_owner(i, p0)
        g.set_base_stock(i, 90, 90, 90)
      end
    end
  end
  local n, code = g.add_pill(ENEMY_PILL[1], ENEMY_PILL[2], ENEMY, ENEMY_PILL[3])
  if not n then g.log("NPAIR add enemy pill refused: " .. tostring(code)) end
  for _, q in ipairs(OUR_PILLS) do
    n, code = g.add_pill(q[1], q[2], p0, 15)
    if not n then g.log("NPAIR add our pill refused: " .. tostring(code)) end
  end
  for k, q in ipairs(PAIR) do
    n, code = g.add_pill(q[1], q[2], g.NEUTRAL, q[3])
    if not n then g.log("NPAIR add neutral pill refused: " .. tostring(code)) end
    A.pair[k] = n
  end
  local t = { slot = p0, name = "HELM", team = 0 }
  if TOKENS ~= "" then t.init = g.init_tokens(TOKENS) end
  g.spawn_bot(t)
  g.log(string.format("NPAIR_ARENA %s want=%s tokens=%s pair=#%s(%d,%d)a%d+#%s(%d,%d)a%d enemy_base=(%d,%d)",
    GATE_NAME or "?", WANT, TOKENS, tostring(A.pair[1]), PAIR[1][1], PAIR[1][2], PAIR[1][3],
    tostring(A.pair[2]), PAIR[2][1], PAIR[2][2], PAIR[2][3], ENEMY_BASE[1], ENEMY_BASE[2]))
end

function on_choose_start(g, p)
  if p == p0 then return 1 end
  return nil
end

-- A bot reads a hostile base's armour only from EVENT_BASE_STOCK (sent on a
-- change): flip the mines 90/89 every PERIOD ticks so the reading stays
-- fresh. Armour is never healed.
local function assert_stock(g)
  local b = A.eb and g.base(A.eb)
  if not b or b.owner ~= ENEMY then return end
  A.flip = 1 - A.flip
  local arm = b.armour
  if A.eb_arm0 and arm > A.eb_arm0 then arm = A.eb_arm0 end
  g.set_base_stock(A.eb, arm, 0, 90 - A.flip)
end

local function pair_state(g)
  local s, dead = {}, false
  for k, n in ipairs(A.pair) do
    local p = n and g.pill(n)
    s[#s + 1] = string.format("#%s %s/%s", tostring(n), tostring(p and p.owner), tostring(p and p.armour))
    if p and (p.owner == p0 or (p.armour or 1) <= 0) then dead = true end
  end
  return table.concat(s, " "), dead
end

function on_tank_killed(g, victim, killer, cause, scripted)
  if victim == p0 then
    A.tank_dead = A.tank_dead + 1
    g.log(string.format("NPAIR_TANK died t=%d cause=%s", g.tick(), tostring(cause)))
  end
end

function on_tick(g, tick)
  local t = g.tank(p0)
  if not A.stocked and t and not t.dead then
    A.stocked = true
    g.set_stocks(p0, { armour = 40, shells = 40, trees = 17, mines = 39 })
    local b = A.eb and g.base(A.eb)
    A.eb_arm0 = b and b.armour or 90
    return
  end
  if not A.filled and t and not t.boat and not t.dead and (t.mx ~= SPAWN[1] or t.my ~= SPAWN[2]) then
    A.filled = true
    g.set_tile(SPAWN[1], SPAWN[2], g.TERRAIN.grass)
  end
  if tick >= A.next_stock then
    A.next_stock = tick + PERIOD
    assert_stock(g)
  end
  if A.decided then return end
  local b = A.eb and g.base(A.eb)
  if b and not A.eb_hit and A.eb_arm0 and (b.owner ~= ENEMY or b.armour < A.eb_arm0) then
    A.eb_hit = tick
    g.log(string.format("NPAIR enemy base shot t=%d armour %d", tick, b.armour))
  end
  if not A.pair_hit then
    for k, n in ipairs(A.pair) do
      local p = n and g.pill(n)
      if p and p.owner ~= p0 and (p.armour or 0) < PAIR[k][3] then
        A.pair_hit = tick
        g.log(string.format("NPAIR neutral pill #%d hit t=%d armour %d", n, tick, p.armour))
      end
    end
  end
  local ps, dead = pair_state(g)
  if dead and not A.pair_dead then
    A.pair_dead = tick
    g.log(string.format("NPAIR neutral pill down t=%d %s", tick, ps))
  end
  if WANT == "bug" and A.eb_hit and not A.pair_hit then
    A.decided = { true, string.format("enemy base shot t=%d, pair untouched", A.eb_hit) }
  elseif WANT == "bug" and A.pair_hit then
    A.decided = { false, string.format("a neutral pill was shot t=%d (base %s)", A.pair_hit, tostring(A.eb_hit)) }
  elseif WANT == "fix" and A.pair_dead and not A.eb_hit then
    A.decided = { true, string.format("neutral pill down t=%d before any base shot", A.pair_dead) }
  elseif WANT == "fix" and A.eb_hit and not A.pair_dead then
    A.decided = { false, string.format("enemy base shot t=%d first (pair hit %s)", A.eb_hit, tostring(A.pair_hit)) }
  end
  if A.decided then
    g.log("NPAIR_RESULT " .. (GATE_NAME or "?") .. " " .. (A.decided[1] and "pass: " or "fail: ") .. A.decided[2])
  end
  if t and tick >= A.next_trace then
    A.next_trace = tick + 500
    g.log(string.format("NPAIR trace t=%d tank (%d,%d) dead=%s arm=%s sh=%s tr=%s base=%s pair: %s",
      tick, t.mx, t.my, tostring(t.dead), tostring(t.armour), tostring(t.shells), tostring(t.trees),
      tostring(b and b.armour), ps))
  end
end

VERDICT_CHECK = function(g)
  if A.decided then return A.decided[1], A.decided[2] end
  return false, string.format("round over undecided: base hit %s, pair hit %s, tank deaths %d",
    tostring(A.eb_hit), tostring(A.pair_hit), A.tank_dead)
end
