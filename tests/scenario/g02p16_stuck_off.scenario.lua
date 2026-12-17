-- g02p16_stuck_off -- STUCK_IGNORE_DEFEND_STAY false for p0-1 (the BEFORE
-- run).
-- REFIT video pair g02p16_stuck_off / g02p16_stuck_on (2026-12-14):
--   STUCK_IGNORE_DEFEND_STAY: a defend_pill tank that stands on the stay
--     spot the previous think picked (goals.defend_stay_holding) holds
--     still on purpose. The stuck check does not count it: no STUCK_BLOCK,
--     no blacklist, no goal clear, no escape.
--
-- THE CASE, hvm11 g02 (HELM p0-1 vs MAST p2-3), debug session
-- winbolo-combined/build/debug_sessions/20261214_160405_1_part16of28:
--   brain t=81751: p2 shoots our pill #9 (125,142) dead. p1 takes
--   defend_pill on the dead #9 (DEFEND_DEAD ROW, enemy p3 5-7 tiles from
--   it) and holds its stay spot (131,139), 6.7 tiles away (DEFEND_STAY
--   why=here_safe). t=82065: STUCK_BLOCK pos=(131,139) goal=defend_pill
--   blacklists #9's square for 600 ticks and clears the defend (ATTACK_CLEARED
--   why: stuck (nav)). p3 picks #9 up at about t=82286.
--
-- THE MAP, maps/g02p16_stuck_off.map (the _on map is the same file), is
-- g02's whole field at engine tick 163500 (brain t=81750) from the session's
-- brainrec.btr: terrain with its walls, roads and cut forest; the 16 pills
-- and 16 bases in g02's order; the 4 starts. Made with btr_state.py +
-- g066_map.py (gh_util_tests/tools, not in the tree). Its terrain midpoint
-- is (126,126): no recentre.
--
-- THE STATE, set by this script from the same frame (btr + player jsonl):
-- every pill's owner and armour, the carried pill, every base's owner and
-- stocks, each tank's square, facing and stocks:
--   #9 (125,142) ours (p1), armour 0: dead, on the map
--   p0 (ours)  (129,113) HELM, a25 s8 m7 t21, carries #13 (g02: refuel)
--   p1 (ours)  (131,134) HELM, a40 s24 m40 t5 (g02: defend_pill #9)
--   p2 (enemy) (112,142) preset=mast, a40 s0 m0 t0: in g02 p2 was dead at
--     this frame and came back at its start (112,142) at t=81965 with these
--     stocks; here it starts there at once
--   p3 (enemy) (117,144) preset=mast, a25 s15 m15 t10 (g02: capture_pill
--     of its team's dead #2 at (118,139))
-- Nothing is scripted after the start: no pill anger, health or damage.
--
-- NOT COPIED: what each brain remembers (all start fresh); positions inside
-- a square; tank speeds (all start still); pill anger; the game clock (g02
-- was about 27 min 15 s in); p2's dead time.
--
-- STAGED, NOT A REPLAY: the frame is the tick #9 died, 315 brain ticks
-- before g02's STUCK_BLOCK. Every bot starts fresh.
--
-- THE MECHANISM: the defend's stay spot is p1's own square when it is
-- safe, so p1 stops there and waits for p3. The stuck check counts "has a
-- goal, same square" ticks; after 150 brain ticks it blames the dest (#9's
-- square), blacklists it and clears the defend.
--
-- WHAT THIS ARENA CHECKS (Andrew, Dec 14: the two videos look the same):
-- p1 never moves in either run, and enemy p3 picks #9 up in both (brain
-- t=487). The pair checks only that the stuck check does not drop the
-- defend while p1 holds its stay spot (off: STUCK_BLOCK + "stuck (nav)"
-- clear at t=362; on: the defend runs to DEFEND_DEAD_END at t=488). It does
-- NOT check that #9 is kept.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min). The arena start (+0) is
-- g02's brain t=81750.
--
-- RESULT (logged, G02P16_RESULT): #9's owner and carrier over time, tank
-- deaths. The defend decisions are print2 lines in the debug session
-- (DEFEND_DEAD, DEFEND_STAY, STUCK_BLOCK, ATTACK_CLEARED).
-- This BEFORE run shows the drop: PASS here = the brain lines say p1 held
-- a defend stay spot and a STUCK_BLOCK hit the defend_pill goal.
--
-- GATE: ticks=3600 bots=0 ai=yesfull gametype=tournament
-- GATE: print2=DEFEND_STAY\st=\d+\spill#9\sat=\((\d+.\d+)\)\sspot=\(\1\)
-- GATE: print2=STUCK_BLOCK\st=\d+\spos=\(\d+.\d+\)\sgoal=defend_pill
-- GATE: skip=video arena (knob on/off pair), not a gate test; run alone with --only g02p16_stuck_off --run-skipped

local TOKENS = "cfg=STUCK_IGNORE_DEFEND_STAY=false"
local RUN_END = 3000                  -- engine ticks after the start (30 s)
local P9 = 10                         -- script n = g02 # + 1
local TAG = "G02P16"

-- g02 engine tick 163500. Pills and bases in the map's order (script n =
-- g02 # + 1). o = owner seat, carry = the seat that holds it.
local PILLS = {
  [0] = { o = 1, a = 15 },   -- (128,123)
  [1] = { o = 3, a = 11 },   -- (119,140)
  [2] = { o = 2, a = 0 },    -- (118,139) dead, p2 dropped it when it died
  [3] = { o = 2, a = 15 },   -- (121,142)
  [4] = { o = 1, a = 15 },   -- (133,117)
  [5] = { o = 1, a = 15 },   -- (124,130)
  [6] = { o = 0, a = 15 },   -- (127,131)
  [7] = { o = 0, a = 15 },   -- (141,123)
  [8] = { o = 1, a = 15 },   -- (135,110)
  [9] = { o = 1, a = 0 },    -- (125,142) THE PILL, dead
  [10] = { o = 3, a = 15 },  -- (122,129)
  [11] = { o = 3, a = 15 },  -- (112,120)
  [12] = { o = 1, a = 15 },  -- (127,133)
  [13] = { o = 0, a = 0, carry = 0 },   -- in p0's tank
  [14] = { o = 0, a = 14 },  -- (132,118)
  [15] = { o = 0, a = 15 },  -- (136,126)
}
local BASES = {   -- owner, armour, shells, mines
  [0] = { 3, 83, 60, 86 }, { 2, 51, 43, 49 }, { 0, 90, 90, 90 }, { 0, 50, 16, 90 },
  { 0, 37, 8, 89 }, { 0, 20, 4, 40 }, { 1, 16, 4, 15 }, { 1, 4, 4, 4 },
  { 2, 60, 38, 60 }, { 2, 60, 58, 60 }, { 3, 90, 28, 90 }, { 1, 90, 12, 90 },
  { 1, 90, 32, 90 }, { 0, 12, 12, 12 }, { 1, 12, 0, 12 }, { 0, 0, 0, 0 },
}
local TANKS = {
  [0] = { x = 129, y = 113, dir = 65, armour = 25, shells = 8, mines = 7, trees = 21, team = 1, tok = TOKENS },
  [1] = { x = 131, y = 134, dir = 124, armour = 40, shells = 24, mines = 40, trees = 5, team = 1, tok = TOKENS },
  [2] = { x = 112, y = 142, dir = 31, armour = 40, shells = 0, mines = 0, trees = 0, team = 2, tok = "preset=mast" },
  [3] = { x = 117, y = 144, dir = 138, armour = 25, shells = 15, mines = 15, trees = 10, team = 2, tok = "preset=mast" },
}
local NAMES = { [0] = "HELM Monet", [1] = "HELM Warhol", [2] = "MAST Jet Li", [3] = "MAST Jackie" }

local frame = 0
local spawned = {}
local phase = "setup"
local A = { start = nil, lost = nil, ours = nil, last = nil }

function on_choose_start(g, p) return (p % 4) + 1 end

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

local function place(g, p)
  local s = TANKS[p]
  g.teleport(p, s.x, s.y, s.dir)
  g.set_boat(p, false); g.set_speed(p, 0)
end

local function set_world(g)
  for i = 0, 15 do
    local s, n = PILLS[i], i + 1
    if s.carry then
      local ok, e = g.give_pill(s.carry, n)
      if not ok then g.log(TAG .. " give_pill #" .. i .. " refused: " .. tostring(e)) end
    elseif s.o then
      local ok, e = g.set_pill_owner(n, s.o)
      if not ok then g.log(TAG .. " set_pill_owner #" .. i .. " refused: " .. tostring(e)) end
      g.set_pill_armour(n, s.a)
    else
      g.set_pill_armour(n, s.a)
    end
  end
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
  g.log(string.format("%s placed tick %d (+%s) pill %d (g02 #%d) by p%d at (%s,%s) armour %d",
    TAG, g.tick(), rel(g.tick()), n, n - 1, p, tostring(pl and pl.x), tostring(pl and pl.y), armour))
end

function on_tank_killed(g, p, killer, cause)
  if phase ~= "run" then return end
  g.log(string.format("%s tank killed tick %d (+%s) p%d killer=%s cause=%s",
    TAG, g.tick(), rel(g.tick()), p, tostring(killer), tostring(cause)))
end

local function watch_p9(g, tick)
  local p = g.pill(P9)
  local a = p and p.armour or -1
  local o = p and p.owner
  local key = string.format("a%d o%s t%s", a, tostring(o), tostring(p and p.in_tank))
  if key ~= A.last then
    A.last = key
    g.log(string.format("%s #9 tick %d (+%d) armour=%d owner=%s in_tank=%s at=(%s,%s)",
      TAG, tick, tick - A.start, a, tostring(o), tostring(p and p.in_tank),
      tostring(p and p.x), tostring(p and p.y)))
  end
  if not A.lost and (not p or (o ~= 0 and o ~= 1)) then A.lost = tick - A.start end
  if not A.ours and p and p.in_tank and (o == 0 or o == 1) then A.ours = tick - A.start end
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
      local fp = g.pill(P9)
      g.log(string.format("%s start tick %d frame %d #9=(%d,%d) a%d o%s tokens=%s",
        TAG, A.start, frame, fp.x, fp.y, fp.armour, tostring(fp.owner), TOKENS))
      phase = "run"
    end
    return
  end

  local rt = tick - A.start
  watch_p9(g, tick)
  if rt % 100 == 0 then
    for p = 0, 3 do
      local t = g.tank(p)
      if t then
        g.log(string.format("%s state +%d p%d (%s,%s) a%s s%s", TAG, rt, p, tostring(t.mx), tostring(t.my),
          tostring(t.armour), tostring(t.shells)))
      end
    end
  end
  if rt >= RUN_END then
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

-- The verdict is the brain lines (GATE print2 / print2_not above); the
-- script logs #9's fate for the video.
VERDICT_CHECK = function(g)
  local s = string.format("p9_lost=%s p9_ours_in_tank=%s tokens=%s",
    A.lost and ("+" .. A.lost) or "no", A.ours and ("+" .. A.ours) or "no", TOKENS)
  g.log(TAG .. "_RESULT " .. s)
  return true, s
end
