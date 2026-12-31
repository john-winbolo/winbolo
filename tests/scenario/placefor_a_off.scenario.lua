-- placefor_a_off -- PLACE_FOREST_PENALTY and PLACE_FOREST_SPIRAL false (MAST rule), other knobs HELM.
-- REFIT video pair placefor_a_off / placefor_a_on for PLACE_FOREST_PENALTY
-- and PLACE_FOREST_SPIRAL (Andrew 2026-12-13: "If the tile picked for
-- building is a forest, we immediately search N squares in a spiral around
-- it and try to find a tile within 15% of that score and take the first
-- match.")
-- (Andrew 2026-12-12: "Put the score of placement positions directly on
-- trees lower. Building in a tree requires farming the tree first, which is
-- slow. It could happen if needed but we want to penalize it.").
-- Ground: the placeflip_a_off field (map copy). p0 (HELM) carries 2 pills.
-- Tile A (131,126) is FOREST. In the place scan it scores about 398, and
-- the best grass tiles are about 20 lower ((130,132) about 377, (129,134)
-- about 380). Enemy pill #3 (124,138) stays p2's the whole time (no ours
-- half) and is hit 3 times every 3 s, so it stays angry.
-- p0 has 7 shells as in g13, and in the first runs (pf21) it went to refuel
-- before it placed. Here p0 and p1 run with cfg=TEST_NEVER_REFUEL_CHANCE=1
-- (test aid: every refuel candidate is rejected), so p0 goes on to place.
-- Base #5 (p2's) has full armour here (4 in g13: p0 went to take it, and
-- the take moved the scores).
-- Knobs off: A wins and the builder cuts the tree first (run pf28: cut at
-- +810, then the pick moved to B and the pill went down there at +1998).
-- Penalty alone (run pf28, PLACE_PICK_HOLD on): the first scan saw only
-- forest tiles, the hold kept A (338) against B (380, need 390), and the
-- tree was cut. Knobs on: the spiral round A takes a grass tile within
-- 15 % of A's score without the penalty, before the hold.
-- PASS = p0's first pill goes down within 20 s on a tile that was not
-- forest at the start, and no forest square in the box around p0's drive
-- is cut before it.
-- The rest of this header is placeflip_a_off's (the map and the state).
--
-- THE MAP, maps/placefor_a_off.map (a copy of placeflip_a_off.map), is g13's WHOLE field at engine tick
-- 62780 (brain t=31390) from the session's brainrec.btr (terrain with its
-- built walls, roads, craters, rubble and cut forest; the 16 pills and 16
-- bases in g13's order; the 4 starts). Made with
-- gh_util_tests/tools/btr_state.py + g066_map.py (not in the tree).
--
-- THE STATE, set by this script from the same btr frame: every pill's
-- owner and armour, the carried pills (#14 #15 by p0), every
-- base's owner and stocks, and the tanks on their squares:
--   p0 (ours, HELM)   (144,128) dir 130  a40 s7  m5  t21, 2 pills
--                     (g13: (139,126); 5 tiles further east here, so the
--                     drive lasts long enough for several rescans)
--   p1 (ours, HELM)   (143,131) dir 233
--   p2 (enemy)        (118,132), idle (g13: (120,133))
--   (g13 p3 (127,111) left out: its pills and bases are p2's)
-- g13 #1 (script n 2) was in p3's tank; here it is taken off the map
-- (first tries: p3 put it down next to p0, or p0 went to capture it).
-- p1-p3 stocks are not in the btr; they are the session's first jsonl rows
-- (brain t=32051), with full armour.
--
-- THE ENEMY TANK is idle (tests/brains/idle.lua), parked out of our pills'
-- range. Earlier tries ran it on GoalHunter preset=mast with
-- TEST_FORCE_GOAL=attack_pill on our #4 (124,139), as g13 p2 did; its hits
-- on #4 pulled p0 to defend_pill #4 before the pick could flip (runs pf7,
-- pf8). A tank's own threat is small (at most 10 x 1.5 = 15 on sc6), so the
-- tank is not what moves the score.
--
-- THE SWING. What moved sc6 in g13 was enemy pill danger near the south
-- tiles: #3 (124,138), 6 tiles from (129,134), was being shot (armour 15 at
-- t=31414 to 0 at t=31565), and a pill that is hit gets angry (world.lua
-- PILL_ANGER_BUMP; gh_threat danger = 8 + 200 x anger). sc6 on (129,134)
-- ran -157, -196, -293, -254. Here the script repeats a 3 s cycle on #3:
--   +0.0 s  #3 is p2's at armour 15; three 1-armour hits at +0.2/+0.4/+0.6
--           (anger 1.0: sc6 on (129,134) about -186, north tile wins);
--   +1.5 s  #3 is p1's (ours) at 15 (no enemy danger: a south tile wins).
-- A dead #3 (armour 0) gave the same swing but p0 went to capture it (pf11).
--
-- NOT COPIED: what each brain remembers (all start fresh); positions inside
-- a square; tank speeds (all start still); shells in the air; pill reload
-- and base refuel timers; the game clock (g13 was about 10 min in).
--
-- RESULT (logged, PF_RESULT): p0's pill placements in the window, p0's
-- turn-backs (a heading change of 90 degrees or more between two samples
-- 0.5 s apart while moving), and how close p0 got to each of the two tiles.
-- The place picks themselves are print2 lines (PLACE_CAND_TOP pick=,
-- PF_PATH dest=) in the debug session; a scenario cannot see them.
-- PASS = p0 put a pill down within PLACE_BY (20 s). With no swing (run pf5,
-- p0 from (139,126)) p0 put it down on (129,134) at +574 (5.7 s).
--
-- Clock: game.tick() counts 100 a second (README, "The clock doubled").
--
-- GATE: ticks=9000 bots=0 ai=yesfull gametype=open
-- GATE: skip=video arena (knob on/off pair), not a gate test; run alone with --only placefor_a_off --run-skipped

local WINDOW = 6000                        -- 60 s from the start
local PLACE_BY = 2000                      -- PASS: p0 puts a pill down within 20 s
local TOKENS = "cfg=TEST_NEVER_REFUEL_CHANCE=1;cfg=PLACE_FOREST_PENALTY=false;cfg=PLACE_FOREST_SPIRAL=false"   -- p0 / p1 extra init tokens (knobs)
local TILE_A = { 131, 126 }                -- g13's first pick
local TILE_B = { 129, 134 }                -- g13's second pick
local P4 = { n = 5, x = 124, y = 139, a = 11, keep = 6 }   -- script n = g13 # + 1
-- Enemy pill #3 (124,138), 6 tiles from TILE_B: its danger swings the south
-- tile's threat (sc6). Each cyc: p2's at full armour plus 3 hits (anger up),
-- then ours from dead_at (no enemy danger). See THE SWING.
local P3 = { n = 4, o = 2, ours = 1, a = 15, cyc = 300, dead_at = -1 }   -- never ours here
local SWING = { 4 }      -- script n of g13 #3 (124,138)
local SAY = { [0] = "cfg=TEST_GOAL_SAY=2", [1] = "cfg=TEST_GOAL_SAY=1" }
local OUR = { [0] = true, [1] = true }
local PREROLL_MAX = 100                    -- the foe is idle: no first hit to wait for
local ENEMY = { 2 }                        -- p3 not spawned: its pills and bases are p2's

-- g13 engine tick 62780. Pills and bases in the map's order (script n =
-- g13 # + 1). o = owner seat (nil = neutral), carry = the seat that holds it.
local PILLS = {
  [0] = { o = 2, a = 15 },             -- (126,127)
  [1] = { gone = true },               -- in p3's tank in g13: taken off the map here
  [2] = { o = 2, a = 14 },             -- (127,116)
  [3] = { o = 2, a = 15 },             -- (124,138) p2's new pill
  [4] = { o = 1, a = 11 },             -- (124,139) ours, p2's target
  [5] = { o = 2, a = 12 },             -- (123,141)
  [6] = { o = 1, a = 15 },             -- (135,137)
  [7] = { o = 2, a = 15 },             -- (115,136)
  [8] = { o = 2, a = 15 },             -- (125,132)
  [9] = { o = 1, a = 14 },             -- (123,142)
  [10] = { o = 0, a = 15 },            -- (131,130)
  [11] = { o = 1, a = 15 },            -- (135,114)
  [12] = { a = 14 },                   -- (129,122) neutral
  [13] = { a = 15 },                   -- (130,122) neutral
  [14] = { o = 0, a = 0, carry = 0 },  -- in p0's tank
  [15] = { o = 0, a = 0, carry = 0 },  -- in p0's tank
}
local BASES = {   -- owner, armour, shells, mines
  [0] = { 2, 35, 4, 51 }, { 2, 31, 9, 31 }, { 2, 36, 36, 36 }, { 1, 72, 52, 72 },
  { 1, 16, 4, 15 }, { 2, 90, 90, 90 }, --[[ #5: a4 in g13 ]] { 2, 90, 90, 90 }, { 2, 35, 1, 78 },
  { 2, 20, 12, 16 }, { 2, 12, 12, 12 }, { 2, 74, 16, 81 }, { 1, 45, 8, 70 },
  { 0, 48, 0, 65 }, { 0, 12, 4, 10 }, { 1, 4, 4, 4 }, { 2, 90, 40, 90 },
}
local TANKS = {
  [0] = { x = 144, y = 128, dir = 130, armour = 40, shells = 7, mines = 5, trees = 21, team = 1 },
  [1] = { x = 143, y = 131, dir = 233, armour = 40, shells = 5, mines = 6, trees = 22, team = 1 },
  [2] = { x = 118, y = 132, dir = 103, armour = 40, shells = 18, mines = 7, trees = 10, team = 2 },
  [3] = { x = 127, y = 111, dir = 63, armour = 40, shells = 28, mines = 16, trees = 15, team = 2 },
}

local frame = 0
local spawned = {}
local phase = "setup"
local A = { start = nil, placed = {}, turns = 0, last = nil, dmin = { 99, 99 }, samples = 0 }
-- Forest snapshot at the start (the engine terrain code of TILE_A, forest)
-- of a box around p0's drive; a forest square that changes is a cut.
local BOX = { x0 = 115, x1 = 150, y0 = 108, y1 = 148 }
local FOREST, T0 = nil, {}
local function tkey(x, y) return y * 256 + x end
local function snap(g)
  FOREST = g.map_tile(TILE_A[1], TILE_A[2])
  for y = BOX.y0, BOX.y1 do for x = BOX.x0, BOX.x1 do T0[tkey(x, y)] = g.map_tile(x, y) end end
end
local function scan_cuts(g, tick)
  for y = BOX.y0, BOX.y1 do for x = BOX.x0, BOX.x1 do
    local k = tkey(x, y)
    if T0[k] == FOREST and g.map_tile(x, y) ~= FOREST and not (A.cut and A.cut[k]) then
      A.cut = A.cut or {}; A.cut[k] = tick - A.start
      A.first_cut = A.first_cut or string.format("+%d@(%d,%d)", tick - A.start, x, y)
      A.first_cut_rt = A.first_cut_rt or (tick - A.start)
      g.log(string.format("PF forest cut tick %d (+%d) (%d,%d) %d -> %d", tick, tick - A.start, x, y, FOREST, g.map_tile(x, y)))
    end
  end end
end

function on_choose_start(g, p) return (p % 4) + 1 end

local function rel(t) return t and tostring(t - A.start) or "-" end

local function place(g, p)
  local s = TANKS[p]
  g.teleport(p, s.x, s.y, s.dir)
  g.set_boat(p, false); g.set_speed(p, 0)
end

local function set_owned_by(g, who)
  for i = 0, 15 do
    local s, n = PILLS[i], i + 1
    if s.gone then
      -- nothing: removed at setup
    elseif s.o and who[s.o] then
      local ok, e = g.set_pill_owner(n, s.o)
      if not ok then g.log("PF set_pill_owner #" .. i .. " refused: " .. tostring(e)) end
      if not s.carry then g.set_pill_armour(n, s.a) end
    elseif not s.o and who.neutral then
      g.set_pill_armour(n, s.a)
    end
  end
  for i = 0, 15 do
    local b = BASES[i]
    if who[b[1]] then
      g.set_base_owner(i + 1, b[1], true)
      g.set_base_stock(i + 1, b[2], b[3], b[4])
    end
  end
end

local function stock_side(g, who)
  for i = 0, 15 do
    local s = PILLS[i]
    if s.carry and who[s.carry] then
      local ok, e = g.give_pill(s.carry, i + 1)
      if not ok then g.log("PF give_pill #" .. i .. " refused: " .. tostring(e)) end
    end
  end
  for p = 0, 3 do
    if who[p] then
      local s = TANKS[p]
      g.set_stocks(p, { armour = s.armour, shells = s.shells, mines = s.mines, trees = s.trees })
    end
  end
end

local function spawn(g, p)
  spawned[p] = true
  local t = { slot = p, name = OUR[p] and ("HELM" .. p) or ("g13p" .. p), team = TANKS[p].team,
              start = (p % 4) + 1 }
  if OUR[p] then
    local tok = SAY[p]
    if TOKENS ~= "" then tok = tok .. ";" .. TOKENS end
    t.init = g.init_tokens(tok)
  else
    t.brain = "idle"
  end
  local u, err = g.spawn_bot(t)
  if u == nil then g.log("PF spawn_bot(p" .. p .. ") failed: " .. tostring(err)) end
end

function on_pill_placed(g, n, p, armour, scripted)
  if scripted or phase ~= "run" then return end
  local pl = g.pill(n)
  g.log(string.format("PF placed tick %d (+%s) pill %d (g13 #%d) by p%d at (%s,%s) armour %d",
    g.tick(), rel(g.tick()), n, n - 1, p, tostring(pl and pl.x), tostring(pl and pl.y), armour))
  if p == 0 and armour > 0 and g.tick() - A.start <= WINDOW then
    if not A.first_rt and pl then
      A.first_forest = T0[tkey(pl.x, pl.y)] == FOREST
    end
    A.first_rt = A.first_rt or (g.tick() - A.start)
    A.placed[#A.placed + 1] = string.format("+%d@(%s,%s)", g.tick() - A.start,
      tostring(pl and pl.x), tostring(pl and pl.y))
  end
end

function on_tank_killed(g, p, killer, cause)
  if phase ~= "run" then return end
  g.log(string.format("PF tank killed tick %d (+%s) p%d killer=%s cause=%s",
    g.tick(), rel(g.tick()), p, tostring(killer), tostring(cause)))
end

function on_chat(g, p, text, scripted)
  if scripted or phase ~= "run" or p ~= 0 then return end
  if text:sub(1, 8) ~= "goalsay " then return end
  for bt, kind, tgt in text:gmatch("(%d+):([%w_]+):(%-?%d+)") do
    g.log(string.format("PF goal tick %d (+%s) p0 brain t=%s %s#%s", g.tick(), rel(g.tick()), bt, kind, tgt))
  end
end

local function sample(g, tick)
  local t = g.tank(0)
  if not t or t.dead then A.last = nil; return end
  A.samples = A.samples + 1
  for i, q in ipairs({ TILE_A, TILE_B }) do
    local d = math.sqrt((t.mx - q[1]) ^ 2 + (t.my - q[2]) ^ 2)
    if d < A.dmin[i] then A.dmin[i] = d end
  end
  local l = A.last
  if l then
    local dx, dy = t.wx - l.wx, t.wy - l.wy
    if dx * dx + dy * dy >= 128 * 128 then     -- moved half a square or more
      local h = math.atan2(dy, dx)
      if l.h then
        local dh = math.abs(h - l.h)
        if dh > math.pi then dh = 2 * math.pi - dh end
        if dh >= math.pi / 2 then
          A.turns = A.turns + 1
          g.log(string.format("PF turnback tick %d (+%d) p0=(%d,%d) heading %d -> %d deg",
            tick, tick - A.start, t.mx, t.my, math.floor(math.deg(l.h) + 0.5), math.floor(math.deg(h) + 0.5)))
        end
      end
      A.last = { wx = t.wx, wy = t.wy, h = h }
      return
    end
    return
  end
  A.last = { wx = t.wx, wy = t.wy }
end

function on_tick(g, tick)
  frame = frame + 1
  for _, p in ipairs(ENEMY) do
    if not spawned[p] and frame >= 2 * p then spawn(g, p) end
  end
  if frame <= 400 then
    for p = 0, 3 do if spawned[p] then g.set_team(p, TANKS[p].team) end end
  end
  for _, p in ipairs(ENEMY) do if not g.tank(p) then return end end

  if phase == "setup" then
    if frame == 70 or frame == 140 then place(g, 2) end
    if frame == 140 then stock_side(g, { [2] = true }) end
    if frame == 150 then
      g.remove_pill(2)
      set_owned_by(g, { [2] = true, neutral = true })
      g.set_pill_armour(P4.n, P4.a)
      A.pre_from = tick
      phase = "preroll"
    end
    return
  end
  if phase == "preroll" then
    local tp = g.pill(P4.n)
    local hit = tp and not tp.in_tank and tp.armour < P4.a
    if hit or tick - A.pre_from >= PREROLL_MAX then
      g.log(string.format("PF preroll end tick %d (%d after the enemy was set) %s #4 a%s p2=(%d,%d) p3=(%d,%d)",
        tick, tick - A.pre_from, hit and "first hit" or "TIMEOUT", tostring(tp and tp.armour),
        g.tank(2).mx, g.tank(2).my, 0, 0))
      spawn(g, 0); spawn(g, 1)
      phase = "wait_ours"
    end
    return
  end
  local m0, m1 = g.tank(0), g.tank(1)
  if not (m0 and m1) then return end
  if phase == "wait_ours" then
    set_owned_by(g, { [0] = true, [1] = true })
    stock_side(g, { [0] = true, [1] = true })
    g.set_pill_armour(P4.n, P4.a)
    for _, p in ipairs(ENEMY) do
      local s = TANKS[p]
      g.set_stocks(p, { armour = s.armour, shells = s.shells, mines = s.mines, trees = s.trees })
    end
    place(g, 0); place(g, 1)
    A.start = g.tick()
    snap(g)
    g.log(string.format("PF forest code %s at A (%d,%d)", tostring(FOREST), TILE_A[1], TILE_A[2]))
    local tp = g.pill(P4.n)
    g.log(string.format("PF start tick %d frame %d #4=(%d,%d) a%d o%d p0=(%d,%d) p2=(%d,%d) p3=(%d,%d) tokens=%q",
      A.start, frame, tp.x, tp.y, tp.armour, tp.owner, TANKS[0].x, TANKS[0].y,
      g.tank(2).mx, g.tank(2).my, 0, 0, TOKENS))
    phase = "run"
    return
  end

  local rt = tick - A.start
  -- Keep #4 alive and ours (left from the tries with a live p2; the idle
  -- foe does not shoot it, so this does not fire).
  if rt < WINDOW and rt % 10 == 0 then
    local tp = g.pill(P4.n)
    if tp and not tp.in_tank and tp.owner == 1 and tp.armour < P4.keep then
      g.set_pill_armour(P4.n, P4.a)
      A.topups = (A.topups or 0) + 1
    end
  end
  -- Swing the south tile's danger (THE SWING in the header).
  if rt < WINDOW then
    local k = rt % P3.cyc
    for _, n in ipairs(SWING) do
      local tp = g.pill(n)
      if tp and not tp.in_tank and (tp.owner == P3.o or tp.owner == P3.ours) then
        if k == 0 then
          g.set_pill_owner(n, P3.o); g.set_pill_armour(n, P3.a)
        elseif k == 20 or k == 40 or k == 60 then
          g.set_pill_armour(n, P3.a - math.floor(k / 20))
        elseif k == P3.dead_at then
          g.set_pill_owner(n, P3.ours); g.set_pill_armour(n, P3.a)
        end
      end
    end
    if k == 0 then g.log(string.format("PF p3pill enemy tick %d (+%d) #3 a%d, 3 hits follow", tick, rt, P3.a)) end
    if k == P3.dead_at then g.log(string.format("PF p3pill ours tick %d (+%d) #3 a%d", tick, rt, P3.a)) end
  end
  if rt % 50 == 0 then sample(g, tick) end
  if rt % 10 == 0 and rt < WINDOW then scan_cuts(g, tick) end
  if rt % 500 == 0 then
    local t2 = g.tank(2)
    g.log(string.format("PF state +%d p0=(%d,%d) a%d s%d pills=%s p2=(%d,%d) a%d #4 a%s o%s",
      rt, m0.mx, m0.my, m0.armour, m0.shells, tostring(m0.pills), t2.mx, t2.my, t2.armour,
      tostring(g.pill(P4.n).armour), tostring(g.pill(P4.n).owner)))
  end
  if rt >= WINDOW then
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("p4_topups=%d placed=%s turnbacks=%d closest A(%d,%d)=%.1f B(%d,%d)=%.1f samples=%d tokens=%q",
    A.topups or 0, #A.placed > 0 and table.concat(A.placed, ",") or "none", A.turns,
    TILE_A[1], TILE_A[2], A.dmin[1], TILE_B[1], TILE_B[2], A.dmin[2], A.samples, TOKENS)
  g.log("PF_RESULT " .. s)
  s = s .. string.format(" first_on_forest=%s first_cut=%s", tostring(A.first_forest), A.first_cut or "none")
  g.log("PF_FOREST " .. s)
  if #A.placed == 0 or A.first_rt > PLACE_BY then
    return false, "p0 put no pill down in 20 s; " .. s
  end
  if A.first_forest then
    return false, "p0's first pill went on a tile that was forest; " .. s
  end
  if A.first_cut_rt and A.first_cut_rt <= A.first_rt then
    return false, "a forest square was cut before p0's first pill; " .. s
  end
  return true, s
end
