-- g04p1_dblarm_on -- PT2_DBL_MIN_ARMOUR_GATE true (HELM default) for p0-1 (the FIXED run).
-- REFIT video pair g04p1_dblarm_off / g04p1_dblarm_on for the 2026-12-15 fix:
--   PT2_DBL_MIN_ARMOUR_GATE: a double take (PT2 chain, two pills in one
--     run) needs our armour >= ATTACK_PILL_RISKY_ARMOUR. Below it the take
--     plans no chain (pt2_attack.build_inp, inp.chains = false) and a cached
--     double take gives no discount. Single takes keep today's rules.
--
-- THE CASE, hvm13 g04 (HELM p0-1 vs MAST p2-3, Chew Toy 3 Corners), debug
-- session winbolo-combined/build/debug_sessions/
-- 20261214_231939_1_hvm13_g04chew_L_part1of45:
--   brain t=1047: p1 at (150,121), armour 20, shells 27, picks
--   attack_pill #4 (141,126) as a double take, chain 4-5, both neutral
--   ("BLITZ_DBL_SOLO ... why=shadow -- double take, no blitz").
--   t=1053: PT2_DRIVE ... armour=20 kills=2 (chain A = #5, then #4).
--   Its own base #7 (140,137) is farther than the pills, so
--   REFUEL_BEFORE_NEW_TAKE does not fire; the +100 risky penalty below
--   armour 30 is shrunk by the pool-6 factors (raw 176.8 to eff 48.9).
--
-- THE MAP, maps/g04p1_dblarm_off.map (the _on map is the same file), is
-- g04's whole field at engine tick 2080 (brain t=1040) from the session's
-- brainrec.btr: terrain, the 16 pills and 16 bases in g04's order, the 4
-- starts. Made with btr_state.py + g066_map.py (gh_util_tests/tools, not in
-- the tree). Its terrain midpoint is (126,126): no recentre.
--
-- THE STATE, set by this script from the same frame (btr + player jsonl,
-- brain t=1040):
--   all 16 pills neutral; #4 (141,126) armour 14, #5 (141,125) armour 15
--   base #7 (140,137) ours (p1), base #0 (143,126) ours (p1)
--   p0 (ours)  (128,150) HELM, a15 s28 m0 t12
--   p1 (ours)  (150,121) HELM, a20 s27 m0 t8
--   p2 (enemy) (108,123) preset=mast, a40 s26 m0 t12 (in g04 p2 had just
--              died at t=1043; it is given full armour here, far west)
--   p3 (enemy) (126,109) preset=mast, a30 s21 m0 t8
-- Nothing is scripted after the start: no pill anger, health or damage.
--
-- NOT COPIED: what each brain remembers (all start fresh); positions inside
-- a square; tank speeds (all start still); pill anger; builders (all start
-- in the tank); the game clock (g04 was about 21 s in).
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- RESULT (logged, G04P1_RESULT): #4 and #5 armour and owner over time,
-- each tank's state every 100 ticks, and tank deaths. The brain checks are
-- the GATE print2 lines. This FIXED run plans no double take at armour 20
-- (PT2_DBL_ARMOUR_GATE; no PT2_DRIVE with kills=2 below armour 30). A double
-- take after a refuel (armour 40) is allowed and does show later.
--
-- GATE: ticks=5600 bots=0 ai=yesfull gametype=tournament
-- GATE: print2=PT2_DBL_ARMOUR_GATE\st=\d+\spill#[45]\ssrc=goal\sarmour=20\sneed=30
-- GATE: print2_not=PT2_DRIVE.*armour=[12]?\d\skills=[2-9]
-- GATE: skip=video arena (knob on/off pair), not a gate test; run alone with --only g04p1_dblarm_on --run-skipped

local TOKENS = ""

local RUN_END = 5000                  -- engine ticks after the start (50 s)
local P4N, P5N = 5, 6                 -- script n = g04 # + 1
local TAG = "G04P1"

-- g04 engine tick 2080 (brain t=1040). Pills in the map's order (script
-- n = g04 # + 1), all neutral.
local PILLS = {
  [0] = 11, 13, 15, 15, 14, 15, 15, 14, 15, 15, 14, 15, 15, 15, 14, 15,
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 1, 90, 90, 90 }, { 0, 90, 90, 90 }, { 2, 89, 90, 90 }, { 0, 90, 90, 90 },
  { 0, 90, 90, 90 }, { 0, 90, 90, 90 }, { 1, 90, 90, 90 }, { 1, 90, 90, 90 },
  { 3, 90, 90, 90 }, { 3, 90, 90, 90 }, { 3, 90, 90, 90 }, { 2, 90, 90, 90 },
  { 2, 90, 90, 90 }, { 1, 90, 90, 90 }, { 3, 89, 90, 90 }, { 2, 90, 90, 90 },
}
local TANKS = {
  [0] = { x = 128, y = 150, dir = 158, armour = 15, shells = 28, mines = 0, trees = 12, team = 1, tok = TOKENS },
  [1] = { x = 150, y = 121, dir = 11, armour = 20, shells = 27, mines = 0, trees = 8, team = 1, tok = TOKENS },
  [2] = { x = 108, y = 123, dir = 3, armour = 40, shells = 26, mines = 0, trees = 12, team = 2, tok = "preset=mast" },
  [3] = { x = 126, y = 109, dir = 176, armour = 30, shells = 21, mines = 0, trees = 8, team = 2, tok = "preset=mast" },
}
local NAMES = { [0] = "HELM Monet", [1] = "HELM Warhol", [2] = "MAST Jet Li", [3] = "MAST Jackie" }

local frame = 0
local spawned = {}
local phase = "setup"
local A = { start = nil, last = {}, died = {}, dead4 = nil, dead5 = nil }

function on_choose_start(g, p) return (p % 4) + 1 end

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

local function place(g, p)
  local s = TANKS[p]
  g.teleport(p, s.x, s.y, s.dir)
  g.set_boat(p, false); g.set_speed(p, 0)
end

local function set_world(g)
  for i = 0, 15 do g.set_pill_armour(i + 1, PILLS[i]) end
  for i = 0, 15 do
    local b = BASES[i]
    g.set_base_owner(i + 1, b[1], true)
    g.set_base_stock(i + 1, b[2], b[3], b[4])
  end
  for p = 0, 3 do
    local s = TANKS[p]
    g.set_stocks(p, { armour = s.armour, shells = s.shells, mines = s.mines, trees = s.trees })
  end
end

local function spawn(g, p)
  spawned[p] = true
  local s = TANKS[p]
  local u, err = g.spawn_bot({ slot = p, name = NAMES[p], team = s.team, start = (p % 4) + 1,
                               init = g.init_tokens(s.tok) })
  if u == nil then g.log(TAG .. " spawn_bot(p" .. p .. ") failed: " .. tostring(err)) end
end

function on_pill_placed(g, n, p, armour, scripted)
  if scripted or phase ~= "run" then return end
  local pl = g.pill(n)
  g.log(string.format("%s placed tick %d (+%s) pill %d (g04 #%d) by p%d at (%s,%s) armour %d",
    TAG, g.tick(), rel(g.tick()), n, n - 1, p, tostring(pl and pl.x), tostring(pl and pl.y), armour))
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if scripted or phase ~= "run" then return end
  g.log(string.format("%s builder died tick %d (+%s) p%d at (%d,%d) killer=%s",
    TAG, g.tick(), rel(g.tick()), p, mx, my, tostring(killer)))
end

function on_tank_killed(g, p, killer, cause)
  if phase ~= "run" then return end
  A.died[#A.died + 1] = string.format("p%d+%s(%s)", p, rel(g.tick()), tostring(cause))
  g.log(string.format("%s tank killed tick %d (+%s) p%d killer=%s cause=%s",
    TAG, g.tick(), rel(g.tick()), p, tostring(killer), tostring(cause)))
end

local function watch_pill(g, tick, n)
  local p = g.pill(n)
  local a = p and p.armour or -1
  local o = p and p.owner
  local key = string.format("a%d o%s t%s", a, tostring(o), tostring(p and p.in_tank))
  if key ~= A.last[n] then
    A.last[n] = key
    g.log(string.format("%s #%d tick %d (+%d) armour=%d owner=%s in_tank=%s at=(%s,%s)",
      TAG, n - 1, tick, tick - A.start, a, tostring(o), tostring(p and p.in_tank),
      tostring(p and p.x), tostring(p and p.y)))
  end
  if p and not p.in_tank and a == 0 then
    if n == P4N and not A.dead4 then A.dead4 = tick - A.start end
    if n == P5N and not A.dead5 then A.dead5 = tick - A.start end
  end
end

function on_tick(g, tick)
  frame = frame + 1
  for p = 0, 3 do
    if not spawned[p] and frame >= 2 * (p + 1) then spawn(g, p) end
  end
  if frame <= 400 then
    for p = 0, 3 do if spawned[p] then g.set_team(p, TANKS[p].team) end end
  end
  for p = 0, 3 do if not g.tank(p) then return end end

  if phase == "setup" then
    if frame == 70 or frame == 140 then for p = 0, 3 do place(g, p) end end
    if frame == 150 then
      for p = 0, 3 do place(g, p) end
      set_world(g)
      A.start = tick
      local p4, p5 = g.pill(P4N), g.pill(P5N)
      g.log(string.format("%s start tick %d frame %d #4=(%d,%d) a%d #5=(%d,%d) a%d tokens=%s",
        TAG, A.start, frame, p4.x, p4.y, p4.armour, p5.x, p5.y, p5.armour, TOKENS))
      phase = "run"
    end
    return
  end

  local rt = tick - A.start
  watch_pill(g, tick, P4N)
  watch_pill(g, tick, P5N)
  if rt % 100 == 0 then
    for p = 0, 3 do
      local t, b = g.tank(p), g.builder(p)
      if t then
        g.log(string.format("%s state +%d p%d (%s,%s) a%s s%s b=%s", TAG, rt, p, tostring(t.mx), tostring(t.my),
          tostring(t.armour), tostring(t.shells), tostring(b and b.state)))
      end
    end
  end
  if rt >= RUN_END then
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("p4_dead=%s p5_dead=%s deaths=%s tokens=%s",
    A.dead4 and ("+" .. A.dead4) or "no", A.dead5 and ("+" .. A.dead5) or "no",
    #A.died > 0 and table.concat(A.died, ",") or "none", TOKENS)
  g.log(TAG .. "_RESULT " .. s)
  return true, s
end
