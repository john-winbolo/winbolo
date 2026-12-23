-- fewchoices_g16_off -- PLACE_FEW_CHOICES_DRIVE_CLOSER and PLACE_FRONT_NEAR_CHEB false (as MAST).
-- REFIT video pair fewchoices_g16_off / fewchoices_g16_on for the two
-- placement changes of 2026-12-13 (Andrew's g16 report):
--   PLACE_FEW_CHOICES_DRIVE_CLOSER: when the place scan had few candidates
--     (PLACE_FEW_CHOICES_N = 10 or fewer) and the trigger is only
--     "coverage", the tank does not send the builder from further than
--     PLACE_FEW_CHOICES_MAX_SEND (10) tiles. It drives closer first.
--   PLACE_FRONT_NEAR_CHEB: a square counts as "near the front" for
--     placement when a front-line square is within one square of it in any
--     of the 8 directions (Chebyshev), not only by the old radius.
--
-- THE CASE, hvm7 g16 (Oil Rig Corners), bot p1 (HELM), brain t=11147
-- (engine tick 22294), debug session 20261213_123238_1_part3of32:
--   PSV2 focus = our pill #6 (126,139), no support, defend alarm FULL (an
--   enemy builder at (125,139) builds a wall beside it). p1's tank stands at
--   (132,123), 16 rows north of #6, carrying 2 pills. The scan box is the
--   tank's square +-12, so it ends at row 135: the band round #6 (2 to 4.5
--   tiles) is cut to one row. The scan had 2 candidates and picked
--   (124,135) (score 192). Trigger "coverage" (the tank's square is in
--   enemy pill range), so p1 sent the builder 14.4 tiles. p3's tank sat at
--   (117,141), out of p1's view, and killed the builder at t=11515.
--
-- THE MAP, maps/fewchoices_g16_off.map, is g16's whole field at engine tick
-- 22294 from the session's brainrec.btr (terrain with its walls, roads and
-- cut forest; the 16 pills and 16 bases in g16's order; the 4 starts). Made
-- with gh_util_tests/tools/btr_state.py + g066_map.py (not in the tree).
--
-- THE STATE, set by this script from the same btr frame: every pill's owner
-- and armour, the carried pills, every base's owner and stocks, the tanks:
--   p0 (ours)    (132,115) idle (tests/brains/idle.lua), carries #5
--   p1 (ours)    (132,123) dir 162, GoalHunter HELM, a40 s18 m0 t13,
--                carries #3 and #12
--   p2 (enemy)   (116,134) idle, carries #0
--   p3 (enemy)   (117,138) tests/brains/hunt_builder.lua (g16: (117,141);
--                moved so that its builder has straight walks to #6). It
--                is out of p1's view (x 118..146) and #6's (x 119..133);
--                at x 118 (run fc4) p1 saw it and refused the trip. It
--                sits still until a hostile builder is in its view, then
--                drives at him and shells him. It never shoots tanks or
--                pills. It cannot die (can_die), so our pills do not take
--                it out of the test.
-- p3's builder is ordered to build walls beside #6 (the g16 alarm trigger:
-- an enemy builder at the pill). p1 is put on the field when p3's builder
-- is at #6, so p1's first scans see the alarm.
--
-- NOT COPIED: what each brain remembers (all start fresh); positions inside
-- a square; tank speeds (all start still); p0 and p2 do nothing here; the
-- game clock (g16 was about 3 min in).
--
-- RESULT (logged, FC_RESULT): p1's builder sends (tank square, distance to
-- the square the builder reached), p1's builder deaths and their killer,
-- and p1's pill placements. The place decisions are print2 lines in the
-- debug session (PLACE_CAND_TOP, PLACE_PILL_SETMODE, PLACE_FEW_CHOICES_HOLD,
-- DISPATCH); a scenario cannot see them.
-- PASS = p1 put a pill down within WINDOW and its builder did not die.
-- Runs fc5 (574142832) and fc6 (d94bd473b), 2026-12-13, same result (engine ticks from p1's start):
--   off: brain t=299 PLACE_CAND_TOP n=2 pick (124,135) sc6=-201, DISPATCH
--        reason=coverage from (132,123), ldist 14.4. p3 kills the builder
--        at +770 (g16: +736). FAIL.
--   on:  brain t=299 PLACE_FEW_CHOICES_HOLD ldist=14.4 n_cands=3. The tank
--        drives closer, sees p3 and keeps the builder in (ALARM_SUPPORT_BG
--        hold keepout). No builder death; the pill goes down at (117,115)
--        at +3230. PASS.
--
-- Clock: game.tick() counts 100 a second (README, "The clock doubled").
--
-- GATE: ticks=7000 bots=0 ai=yesfull gametype=open
-- GATE: print2=PLACE_CAND_TOP
-- GATE: print2_not=PLACE_FEW_CHOICES_HOLD
-- GATE: skip=video arena (knob on/off pair), not a gate test; run alone with --only fewchoices_g16_off --run-skipped

local WINDOW = 4500                        -- 45 s from the start
-- PLACE_DEAD_PILL_SPOTS is off in both runs: g16 played without it, and
-- with it the dead neutral #8 (123,130) adds its 49-square disc to the scan
-- (run fc1: 46 candidates, not 2), so the case is not there to test.
-- TEST_NEVER_REFUEL_CHANCE=1 (test aid, as in placefor_a_*): every refuel
-- candidate is rejected. p1 has 18 shells as in g16, and in run fc3 it went
-- to refuel first, then the alarm was over.
local TOKENS = "cfg=TEST_NEVER_REFUEL_CHANCE=1;cfg=PLACE_DEAD_PILL_SPOTS=false;cfg=PLACE_FEW_CHOICES_DRIVE_CLOSER=false;cfg=PLACE_FRONT_NEAR_CHEB=false"   -- p1 init tokens (knobs)
local ME = 1
local FOCUS = { 126, 139 }                 -- our pill #6
local PREROLL_MAX = 1500                   -- wait at most 15 s for p3's builder to reach #6
-- p3's builder: walls beside #6, one after another (g16: (125,139)).
-- Two squares west of #6, on straight walks from p3's tank (a builder
-- stops at a wall or pill in his way). The script puts each square's first
-- terrain back before the next order, so there is always a wall to build.
local WALLS = { { 125, 138 }, { 124, 140 } }
-- THE ANGER. In g16 neutral pill #9 (122,130) was at armour 1 and #8
-- (123,130) at 0: they were being shot just before t=11147, and a pill that
-- is hit gets angry (world.lua PILL_ANGER_BUMP; gh_threat danger = 8 + 200
-- x anger). That anger is what made the squares south of the tank costly
-- (sc6 on (124,135) was -215 in g16 and -21 here without it), so the scan
-- kept only 2 candidates. Here the script hits #9 and enemy #15 (121,130)
-- every 1 s: armour a+2 at +0, a+1 at +0.1 s, a at +0.2 s.
local ANGER = { { n = 10, a = 1 }, { n = 16, a = 14 } }
local ANGER_CYC = 100

-- g16 engine tick 22294. Pills and bases in the map's order (script n =
-- g16 # + 1). o = owner seat (nil = neutral), carry = the seat that holds it.
local PILLS = {
  [0] = { o = 2, a = 15, carry = 2 },  -- in p2's tank
  [1] = { o = 3, a = 14 },             -- (124,121)
  [2] = { o = 1, a = 15 },             -- (131,114)
  [3] = { o = 1, a = 15, carry = 1 },  -- in p1's tank
  [4] = { o = 0, a = 15 },             -- (134,133)
  [5] = { o = 0, a = 15, carry = 0 },  -- in p0's tank
  [6] = { o = 0, a = 15 },             -- (126,139) THE FOCUS
  [7] = { o = 2, a = 15 },             -- (125,112)
  [8] = { a = 0 },                     -- (123,130) neutral, dead
  [9] = { a = 1 },                     -- (122,130) neutral
  [10] = { a = 13 },                   -- (123,122) neutral
  [11] = { a = 13 },                   -- (122,122) neutral
  [12] = { o = 1, a = 15, carry = 1 }, -- in p1's tank
  [13] = { o = 1, a = 15 },            -- (126,112)
  [14] = { o = 2, a = 15 },            -- (121,141)
  [15] = { o = 2, a = 14 },            -- (121,130)
}
local BASES = {   -- owner, armour, shells, mines
  [0] = { 3, 90, 90, 90 }, { 2, 90, 90, 90 }, { 2, 90, 90, 90 }, { 1, 80, 72, 90 },
  { 1, 79, 90, 90 }, { 0, 87, 41, 89 }, { 0, 90, 90, 90 }, { 3, 90, 90, 90 },
  { 2, 81, 45, 90 }, { 2, 15, 75, 90 }, { 3, 59, 86, 90 }, { 1, 90, 90, 90 },
  { 1, 90, 90, 90 }, { 0, 63, 90, 90 }, { 0, 90, 90, 90 }, { 3, 48, 90, 90 },
}
local TANKS = {
  [0] = { x = 132, y = 115, dir = 226, armour = 40, shells = 40, mines = 1, trees = 19, team = 1, brain = "idle" },
  [1] = { x = 132, y = 123, dir = 162, armour = 40, shells = 18, mines = 0, trees = 13, team = 1 },
  [2] = { x = 116, y = 134, dir = 48, armour = 40, shells = 40, mines = 0, trees = 10, team = 2, brain = "idle" },
  [3] = { x = 117, y = 138, dir = 64, armour = 40, shells = 40, mines = 0, trees = 40, team = 2, brain = "hunt_builder" },
}
local OTHERS = { 0, 2, 3 }

local frame = 0
local spawned = {}
local phase = "setup"
local A = { start = nil, placed = {}, sends = {}, deaths = {}, wall_i = 0 }
local send = nil          -- the send in progress: { t, tx, ty, far }

function on_choose_start(g, p) return (p % 4) + 1 end

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

local function place(g, p)
  local s = TANKS[p]
  g.teleport(p, s.x, s.y, s.dir)
  g.set_boat(p, false); g.set_speed(p, 0)
end

local function set_owned_by(g, who)
  for i = 0, 15 do
    local s, n = PILLS[i], i + 1
    if s.o and who[s.o] then
      if not s.carry then
        local ok, e = g.set_pill_owner(n, s.o)
        if not ok then g.log("FC set_pill_owner #" .. i .. " refused: " .. tostring(e)) end
        g.set_pill_armour(n, s.a)
      end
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
      if not ok then g.log("FC give_pill #" .. i .. " refused: " .. tostring(e)) end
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
  local s = TANKS[p]
  local t = { slot = p, name = (p == ME) and "HELM1" or ("g16p" .. p), team = s.team, start = (p % 4) + 1 }
  if p == ME then
    t.init = g.init_tokens(TOKENS)
  else
    t.brain = s.brain
  end
  local u, err = g.spawn_bot(t)
  if u == nil then g.log("FC spawn_bot(p" .. p .. ") failed: " .. tostring(err)) end
end

-- p3's hunter must stay on the field: our pills would kill it.
function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" and n == 3 then return false end
  return true
end

function on_pill_placed(g, n, p, armour, scripted)
  if scripted or phase ~= "run" then return end
  local pl = g.pill(n)
  g.log(string.format("FC placed tick %d (+%s) pill %d (g16 #%d) by p%d at (%s,%s) armour %d",
    g.tick(), rel(g.tick()), n, n - 1, p, tostring(pl and pl.x), tostring(pl and pl.y), armour))
  if p == ME and armour > 0 and g.tick() - A.start <= WINDOW then
    A.placed[#A.placed + 1] = string.format("+%d@(%s,%s)", g.tick() - A.start,
      tostring(pl and pl.x), tostring(pl and pl.y))
  end
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if phase ~= "run" then return end
  g.log(string.format("FC builder died tick %d (+%s) p%d at (%d,%d) killer=%s",
    g.tick(), rel(g.tick()), p, mx, my, tostring(killer)))
  if p == ME then A.deaths[#A.deaths + 1] = string.format("+%d@(%d,%d)by_p%s", g.tick() - A.start, mx, my, tostring(killer)) end
end

function on_tank_killed(g, p, killer, cause)
  if phase ~= "run" then return end
  g.log(string.format("FC tank killed tick %d (+%s) p%d killer=%s cause=%s",
    g.tick(), rel(g.tick()), p, tostring(killer), tostring(cause)))
end

-- p3's builder: the next wall beside #6 whenever he is back in his tank.
local function order_wall(g)
  local b = g.builder(3)
  if not b or b.state ~= "in_tank" then return end
  A.wall_i = A.wall_i % #WALLS + 1
  local w = WALLS[A.wall_i]
  w.t0 = w.t0 or g.map_tile(w[1], w[2])
  if g.map_tile(w[1], w[2]) ~= w.t0 then g.set_tile(w[1], w[2], w.t0) end
  g.set_stocks(3, { trees = 40 })
  g.builder_order(3, "building", w[1], w[2])
end

-- p1's builder: a send starts when he leaves the tank; it ends when he is
-- back in or dead. far = the most squares he got from the tank's square at
-- the send.
local function watch_send(g, tick)
  local b, t = g.builder(ME), g.tank(ME)
  if not b or not t then return end
  if b.state == "going" and not send then
    send = { t = tick, tx = t.mx, ty = t.my, far = 0, fx = b.mx, fy = b.my }
    g.log(string.format("FC send tick %d (+%d) tank=(%d,%d) job=%s", tick, tick - A.start, t.mx, t.my, tostring(b.job)))
  end
  if send then
    local bx, by = math.floor(b.wx / 256), math.floor(b.wy / 256)
    local d = math.sqrt((bx - send.tx) ^ 2 + (by - send.ty) ^ 2)
    if b.state == "going" and b.wx > 0 and d > send.far then send.far, send.fx, send.fy = d, bx, by end
    if b.state == "in_tank" or b.state == "dead" then
      local s = string.format("+%d tank=(%d,%d) far=%.1f@(%d,%d) end=%s",
        send.t - A.start, send.tx, send.ty, send.far, send.fx, send.fy, b.state)
      g.log("FC send end tick " .. tick .. " " .. s)
      A.sends[#A.sends + 1] = s
      send = nil
    end
  end
end

function on_tick(g, tick)
  frame = frame + 1
  for _, p in ipairs(OTHERS) do
    if not spawned[p] and frame >= 2 * (p + 1) then spawn(g, p) end
  end
  if frame <= 400 then
    for p = 0, 3 do if spawned[p] then g.set_team(p, TANKS[p].team) end end
  end
  for _, p in ipairs(OTHERS) do if not g.tank(p) then return end end

  if phase == "setup" then
    if frame == 70 or frame == 140 then for _, p in ipairs(OTHERS) do place(g, p) end end
    if frame == 140 then stock_side(g, { [0] = true, [2] = true, [3] = true }) end
    if frame == 150 then
      set_owned_by(g, { [0] = true, [2] = true, [3] = true, neutral = true })
      order_wall(g)
      A.pre_from = tick
      phase = "preroll"
    end
    return
  end
  if phase == "preroll" then
    local b = g.builder(3)
    local near = b and b.state ~= "in_tank" and b.state ~= "dead"
      and math.abs(b.mx - FOCUS[1]) <= 1 and math.abs(b.my - FOCUS[2]) <= 1
    if near or tick - A.pre_from >= PREROLL_MAX then
      g.log(string.format("FC preroll end tick %d (%d after the order) %s p3 builder=%s (%s,%s)",
        tick, tick - A.pre_from, near and "builder at #6" or "TIMEOUT",
        tostring(b and b.state), tostring(b and b.mx), tostring(b and b.my)))
      spawn(g, ME)
      phase = "wait_me"
    end
    return
  end
  local me = g.tank(ME)
  if not me then return end
  if phase == "wait_me" then
    set_owned_by(g, { [0] = true, [1] = true })
    stock_side(g, { [1] = true })
    place(g, ME)
    A.start = g.tick()
    local fp = g.pill(7)
    g.log(string.format("FC start tick %d frame %d #6=(%d,%d) a%d o%d p1=(%d,%d) p3=(%d,%d) tokens=%q",
      A.start, frame, fp.x, fp.y, fp.armour, fp.owner, TANKS[ME].x, TANKS[ME].y,
      g.tank(3).mx, g.tank(3).my, TOKENS))
    phase = "run"
    return
  end

  local rt = tick - A.start
  if rt % 25 == 0 then order_wall(g) end
  local k = rt % ANGER_CYC
  if k == 0 or k == 10 or k == 20 then
    for _, q in ipairs(ANGER) do
      local tp = g.pill(q.n)
      if tp and not tp.in_tank then g.set_pill_armour(q.n, q.a + 2 - math.floor(k / 10)) end
    end
  end
  watch_send(g, tick)
  if rt % 500 == 0 then
    local t3, b1, b3 = g.tank(3), g.builder(ME), g.builder(3)
    g.log(string.format("FC state +%d p1=(%d,%d) a%d s%d pills=%s builder=%s p3=(%d,%d) p3builder=%s(%d,%d)",
      rt, me.mx, me.my, me.armour, me.shells, tostring(me.pills), tostring(b1 and b1.state),
      t3.mx, t3.my, tostring(b3 and b3.state), b3 and b3.mx or -1, b3 and b3.my or -1))
  end
  if rt >= WINDOW then
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("placed=%s sends=[%s] builder_deaths=%s tokens=%q",
    #A.placed > 0 and table.concat(A.placed, ",") or "none",
    table.concat(A.sends, "; "), #A.deaths > 0 and table.concat(A.deaths, ",") or "none", TOKENS)
  g.log("FC_RESULT " .. s)
  if #A.deaths > 0 then return false, "p1's builder died; " .. s end
  if #A.placed == 0 then return false, "p1 put no pill down; " .. s end
  return true, s
end
