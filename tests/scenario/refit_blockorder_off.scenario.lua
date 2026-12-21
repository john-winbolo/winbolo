-- refit_blockorder_off -- HELM with BLOCKER_BUILD_CLOSEST_FIRST=false: expected to show the bug;
--   p0 builds its outer blockers first and the closest one last; the
--   builder dies on that last trip, next to the neutral pills.
-- REFIT pair refit_blockorder_off / refit_blockorder_on (2026-12-20).
--
-- Andrew, Dec 20 2026, on hvm23 r01_g05_chew (seed 12149105, HELM p0-1 vs
-- MAST p2-3, Chew Toy 3 Corners, HELM lost 4-11): "we should build
-- blockers from closest to pill to outer to avoid this".
--
-- THE CASE, g05 p0 (HELM). p0 takes the neutral pill pair (126,111) and
-- (125,111) (brain #7 and #8, Log Viewer #8 and #9; PT2 double take, chain
-- 7-8) from (118,105). Its plan (PT2_EXTRA_COVER at brain t=3298) has two
-- plan walls and one extra cover wall:
--   brain 3669  wall (122,109)  build_walls idx 1/2   4.5 squares from (126,111)
--   brain 3946  wall (121,108)  build_walls idx 2/2   5.8 squares
--   brain 4365  wall (123,110)  extra cover, substate aim, 3.2 squares
-- The closest wall went up last, as a background trip with the take
-- firing: the pills were angry (pill shots at engine 9064, 9098). Engine
-- 9080 SoundBuild (123,110); engine 9120 SoundManDie (123,110): pill
-- (125,111) killed the builder.
--
-- THE START, engine 6600 (brain 3300): p0 on its base (114,110), armour 40,
-- just before it drives to (118,105) for the take (in g05 it is there by
-- engine 7200). The fresh brain plans the take again.
--
-- THE MAP, maps/refit_blockorder_off.map (the pair's maps are the same
-- file), is g05's whole field at engine 6600 from the series' brainrec.btr
-- (debug series 20261220_191007_1, part 1). It is p0's view of the
-- terrain: enemy mines it could not see are not in it.
--
-- THE STATE (engine 6600, from the .wbv via Log Viewer -dump): every
-- pill's square, owner and armour; the pills in tanks (p1: #9, p2: #13);
-- every base's owner and stock; all 4 tanks' squares, headings and stocks.
-- No pill anger, health or damage is scripted.
--
-- THE TANKS: all four run the real brain, fresh, from their g05 squares.
-- p0 and p1 are HELM; p2 and p3 are MAST (preset=mast), on g05's teams
-- (p0+p1, p2+p3). Nothing is held and nothing is scripted after the start.
-- p0's goal is pinned (cfg=TEST_FORCE_GOAL=attack_pill:125:111) to g05's
-- goal at engine 6584 (brain t=3292, attack_pill mx=125). Unpinned, the
-- fresh brain took pill #15 (119,120) first (run blockorder_b1, Dec 20).
-- Its take plan is pinned (cfg=TEST_FORCE_PT2_DEG=126:111:308) to g05's
-- plan (PT2_DRIVE t=3298 A=(126,111) deg=308.0 kills=2). Unpinned, the
-- fresh brain planned deg=282 with walls west of the pill (run blockorder_b2).
-- Both pins let go for good once the take reaches aim or shoot_pill
-- (cfg=TEST_FORCE_GOAL_RELEASE=true): the bot plays the take by itself. Held
-- to the end, the goal pin sent p0 to capture dead pill #8 beside live pill
-- #7, and pill #7 killed it (run blockorder_f1, Dec 20).
--
-- PASS (the script verdict), within RUN_END engine ticks of the start:
--   off (WANT bug): p0's builder dies.
--   on  (WANT fix): p0 builds at least one wall and its builder lives.
-- The pair differs only in TOKENS/WANT: off runs
-- cfg=BLOCKER_BUILD_CLOSEST_FIRST=false, on runs the HELM default (true);
-- both pin p0's goal (FORCE).
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=6000 bots=0 ai=yesfull gametype=tournament seed=42

local FORCE  = "cfg=TEST_FORCE_GOAL=attack_pill:125:111;cfg=TEST_FORCE_PT2_DEG=126:111:308;cfg=TEST_FORCE_GOAL_RELEASE=true"
local KNOB   = "cfg=BLOCKER_BUILD_CLOSEST_FIRST=false"   -- p1 gets the knob only
local TOKENS = FORCE .. ";" .. KNOB                         -- p0
local ENEMY  = "preset=mast"
local WANT   = "bug"          -- "bug" or "fix"
local TAG    = "BLOCKORDER"

local RUN_END = 4500          -- engine ticks after the start (45 s)
local AFTER   = 300           -- engine ticks to run on after p0's builder dies

-- g05 engine 6600. Index = brain pill # (Log Viewer # - 1). o = owner seat,
-- 255 = neutral. c = the seat carrying it.
local PILLS = {
  [0] = { x = 111, y = 126, o = 255, a = 13 },
  [1] = { x = 111, y = 127, o = 255, a = 14 },
  [2] = { x = 113, y = 130, o = 255, a = 15 },
  [3] = { x = 120, y = 133, o = 255, a = 15 },
  [4] = { x = 141, y = 126, o = 255, a = 13 },
  [5] = { x = 141, y = 125, o = 255, a = 15 },
  [6] = { x = 139, y = 122, o = 255, a = 15 },
  [7] = { x = 126, y = 111, o = 255, a = 14 },
  [8] = { x = 125, y = 111, o = 255, a = 12 },
  [9] = { x = 122, y = 113, o = 1, a = 0, c = 1 },
  [10] = { x = 126, y = 141, o = 255, a = 13 },
  [11] = { x = 127, y = 141, o = 255, a = 14 },
  [12] = { x = 130, y = 139, o = 255, a = 15 },
  [13] = { x = 133, y = 132, o = 2, a = 0, c = 2 },
  [14] = { x = 132, y = 119, o = 255, a = 15 },
  [15] = { x = 119, y = 120, o = 255, a = 14 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 3, 90, 90, 90 },
  [1] = { 2, 90, 90, 90 },
  [2] = { 0, 90, 90, 90 },
  [3] = { 2, 90, 90, 90 },
  [4] = { 2, 90, 90, 90 },
  [5] = { 2, 90, 90, 90 },
  [6] = { 3, 90, 67, 90 },
  [7] = { 3, 38, 74, 70 },
  [8] = { 1, 90, 90, 90 },
  [9] = { 1, 90, 90, 90 },
  [10] = { 1, 90, 90, 90 },
  [11] = { 0, 29, 80, 90 },
  [12] = { 0, 63, 90, 90 },
  [13] = { 3, 90, 90, 90 },
  [14] = { 1, 90, 90, 90 },
  [15] = { 0, 90, 90, 90 },
}
local TANKS = {
  [0] = { x = 114, y = 110, dir = 89, team = 1 },
  [1] = { x = 112, y = 115, dir = 184, team = 1 },
  [2] = { x = 131, y = 130, dir = 129, team = 2 },
  [3] = { x = 140, y = 137, dir = 186, team = 2 },
}
local STOCKS = {
  [0] = { armour = 40, shells = 26, mines = 0, trees = 20 },
  [1] = { armour = 30, shells = 27, mines = 0, trees = 16 },
  [2] = { armour = 25, shells = 13, mines = 0, trees = 10 },
  [3] = { armour = 40, shells = 40, mines = 20, trees = 18 },
}

local ALL = { 0, 1, 2, 3 }

local frame, phase = 0, "setup"
local A = { start = nil, pos = nil, man = nil, built = {}, mandied = nil, killer = nil, died_at = nil,
            out_n = 0, back_n = 0, tankdied = nil, pills = {} }

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

function on_choose_start(g, p) return (p % 4) + 1 end

function can_die(g, kind, n, killer, cause, pill)
  if phase ~= "run" and (kind == "tank" or kind == "builder") then return false end
  return nil
end

function can_build(g, p, action, x, y, n)
  if phase ~= "run" then return false end
  if p == 0 then
    g.log(string.format("%s_BUILD_ASK t=%d (+%s) p0 %s (%d,%d)", TAG, g.tick(), rel(g.tick()), tostring(action), x, y))
  end
  return nil
end

function on_built(g, p, action, x, y, scripted)
  if phase ~= "run" or p ~= 0 then return end
  A.built[#A.built + 1] = string.format("%s(%d,%d)+%s", tostring(action), x, y, rel(g.tick()))
  g.log(string.format("%s_BUILT t=%d (+%s) p0 %s (%d,%d)", TAG, g.tick(), rel(g.tick()), tostring(action), x, y))
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if phase ~= "run" or p ~= 0 or A.mandied then return end
  A.mandied, A.killer = g.tick(), killer
  A.died_at = string.format("(%s,%s)", tostring(mx), tostring(my))
  g.log(string.format("%s_P0_BUILDER_DIED t=%d (+%s) killer=%s at=%s", TAG, g.tick(), rel(g.tick()),
    tostring(killer), A.died_at))
end

function on_tank_killed(g, p, killer, cause, scripted)
  if phase ~= "run" then return end
  if p == 0 and not A.tankdied then A.tankdied = g.tick() end
  g.log(string.format("%s_TANK_DIED t=%d (+%s) p%d killer=%s cause=%s", TAG, g.tick(), rel(g.tick()),
    p, tostring(killer), tostring(cause)))
end

function on_pill_placed(g, n, p, armour, scripted)
  if phase ~= "run" then return end
  g.log(string.format("%s_PILL_PLACED t=%d (+%s) #%d by p%d", TAG, g.tick(), rel(g.tick()), n - 1, p))
end

function on_pill_picked_up(g, n, p, scripted)
  if scripted or phase ~= "run" then return end
  g.log(string.format("%s_PICKUP t=%d (+%s) #%d by p%d", TAG, g.tick(), rel(g.tick()), n - 1, p))
end

local function set_world(g)
  for i = 0, 15 do
    local s, n = PILLS[i], i + 1
    local cur = g.pill(n)
    if not (cur and cur.in_tank) then
      g.move_pill(n, s.x, s.y)
      local ok, e
      if s.o == 255 then ok, e = g.set_pill_owner(n) else ok, e = g.set_pill_owner(n, s.o) end
      if not ok then g.log(TAG .. " set_pill_owner #" .. i .. " refused: " .. tostring(e)) end
      g.set_pill_armour(n, s.a)
      if s.c ~= nil then
        local ok2, e2 = g.give_pill(s.c, n)
        if not ok2 then g.log(TAG .. " give_pill #" .. i .. " refused: " .. tostring(e2)) end
      end
    end
  end
  for i = 0, 15 do
    local b = BASES[i]
    g.set_base_owner(i + 1, b[1], true)
    g.set_base_stock(i + 1, b[2], b[3], b[4])
  end
end

function on_tick(g, tick)
  frame = frame + 1
  -- g05's sides: p0, p1 allied (team 1), p2, p3 allied (team 2). A spawned
  -- bot starts on a team of its own, so the teams are set every frame.
  if frame <= 400 then
    for _, p in ipairs(ALL) do if g.tank(p) then g.set_team(p, TANKS[p].team) end end
  end
  if phase == "setup" then
    if frame == 30 then set_world(g) end
    if frame == 40 then
      for _, p in ipairs(ALL) do
        local mast = p >= 2
        local u, err = g.spawn_bot{ slot = p, name = (mast and "MAST p" or "HELM p") .. p, team = TANKS[p].team,
                                    start = (p % 4) + 1, init = g.init_tokens(mast and ENEMY or (p == 0 and TOKENS or KNOB)) }
        if u == nil then g.log(TAG .. " spawn_bot(p" .. p .. ") failed: " .. tostring(err)) end
      end
      phase = "wait"
    end
    return
  end
  if phase == "wait" then
    for _, p in ipairs(ALL) do if not g.tank(p) then return end end
    set_world(g)
    for _, p in ipairs(ALL) do
      local s = TANKS[p]
      g.teleport(p, s.x, s.y, s.dir); g.set_speed(p, 0); g.set_boat(p, false)
      g.set_stocks(p, STOCKS[p])
    end
    A.start = g.tick()
    -- Two lines: a long START line (all of p0's tokens) is lost from the log.
    g.log(string.format("%s_START t=%d p0=(%d,%d) want=%s", TAG, A.start, TANKS[0].x, TANKS[0].y, WANT))
    g.log(TAG .. "_TOKENS p0=" .. TOKENS)
    phase = "run"
    return
  end
  if phase ~= "run" then return end
  local rt = tick - A.start
  local m0 = g.tank(0)
  if m0 then
    local key = m0.mx * 256 + m0.my
    if key ~= A.pos then
      A.pos = key
      g.log(string.format("%s_POS +%d p0=(%d,%d) arm=%d sh=%d tr=%d", TAG, rt,
        m0.mx, m0.my, m0.armour, m0.shells, m0.trees))
    end
  end
  -- The double-take pills: #7 (126,111) and #8 (125,111), on each change.
  for _, id in ipairs({ 7, 8 }) do
    local pl = g.pill(id + 1)
    local key = pl and string.format("o=%d a=%d tank=%s", pl.owner, pl.armour, tostring(pl.in_tank)) or "gone"
    if key ~= A.pills[id] then
      A.pills[id] = key
      g.log(string.format("%s_PILLHP +%d #%d %s", TAG, rt, id, key))
    end
  end
  local b0 = g.builder(0)
  if b0 then
    -- in_tank, going, returning, parachuting or dead.
    local man = b0.state
    if man ~= A.man then
      if man == "going" then A.out_n = A.out_n + 1 end
      if man == "in_tank" and A.man == "returning" then A.back_n = A.back_n + 1 end
      A.man = man
      g.log(string.format("%s_MAN +%d p0 builder %s at (%d,%d) job=%s", TAG, rt, man,
        b0.mx, b0.my, tostring(b0.job)))
    end
  end
  local done = rt >= RUN_END or (A.mandied and tick - A.mandied >= AFTER)
  if done then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("builder_died=%s killer=%s at=%s trips=%d back=%d built=%s",
    rel(A.mandied), tostring(A.killer), tostring(A.died_at), A.out_n, A.back_n,
    (#A.built > 0) and table.concat(A.built, ",") or "-")
  s = s .. string.format(" tank_died=%s pill7=[%s] pill8=[%s]", rel(A.tankdied),
    tostring(A.pills[7]), tostring(A.pills[8]))
  g.log(string.format("%s_END t=%d (+%s)", TAG, g.tick(), rel(g.tick())))
  g.log(TAG .. "_RESULT " .. s)
  local bug = A.mandied ~= nil
  if WANT == "bug" then
    return bug, (bug and "p0's builder died (the bug shows): " or "p0's builder lived: ") .. s
  end
  return (not bug) and #A.built >= 1, s
end
