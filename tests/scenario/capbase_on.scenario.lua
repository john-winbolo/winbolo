-- capbase_on -- BASE_KILL_FORCE_CAPTURE on for p0 (the FIXED run; the
-- knob's default, so no token). The same script as capbase_off.
-- REFIT pair capbase_off / capbase_on (2026-12-15).
--
-- Andrew, Dec 15 2026, watching arena_videos/hvm15_sf_g04_0.1.mp4: "This
-- needs a refit: after shooting down base 7, it almost always should be
-- forced to drive over it before moving on to another goal".
--
-- THE CASE, hvm15 g04 (HELM p0-1 vs MAST p2-3, Chew Toy 3 Corners), run dir
-- pt2_prof_nov25/v2cap/tierbench/hvm15_20261215/games/r01_g04_chew, debug
-- session 20261215_124143_1_part4of19 (engine 31500-42000):
--   p0 starts attack_base #7 (140,137) at brain 19851 (engine ~39702) with
--   18 shells. At brain 20119 the base reads capturable and init.lua turns
--   the goal into capture_base #7 (1 shell left). At brain 20150 a timer
--   replan picks refuel_at_base #13: the eval queue built before the kill
--   had only base #2 (109,126) in pool 3, so finalize found no row for #7,
--   and the shell gate ("capture_base needs 10 shells to start (have 1)")
--   threw out the #2 row. p0 never drives over #7.
--
-- THE MAP, maps/capbase_on.map (the same file as capbase_off.map), is g04's
-- whole field at engine tick 39690 from part 4's brainrec.btr: terrain,
-- the 16 pills and 16 bases in g04's order, the 4 starts. Made with
-- btr_state.py + g066_map.py (gh_util_tests/tools, not in the tree). Its
-- terrain midpoint is (126,126): no recentre.
--
-- THE STATE, set by this script from the same frame (engine 39690):
--   every pill's square, owner and armour (p1's pills go to p0);
--   every base's owner and stock (p1's bases go to p0). #7 (140,137) is
--     p3's (armour: STAGED below); #2 (109,126) is p2's with 0 armour (capturable,
--     the pool 3 row the queue held in g04); #13 (133,133) and #5 are ours.
--   p0 (HELM): armour 40, 0 mines, 13 trees as in g04, builder in the
--     tank.
--
-- STAGED, NOT COPIED: p0 starts at (135,134), 2 squares from g04's
-- (137,133), with 19 shells (g04: 18), and #7 holds 90 armour (g04: 77,
-- restocking while shot). With these, p0 fires from (136,136) and the
-- kill leaves 1 shell, as in g04 (fires from (136,134), 1 shell left), and
-- the kill falls just after a replan: the g04 order of events. From
-- g04's own square p0 drives next to #7 and drives over it before the
-- next replan. Pill #7 (112,132), p1's and dead at engine 39690 and p3's
-- at 40300, is p3's at armour 15: as ours, a fresh brain went to pick it
-- up first. Our p1 (not spawned); memory (every brain starts fresh);
-- speeds (all start still); shells in the air; the enemy tanks' squares
-- (g04's were near #2).
--
-- THE ENEMY TANKS p2 and p3 stand on far bases of their own (#10 and #8)
-- and never fire: preset=mast with cfg=TANK_COMBAT_ENABLED=false, put back
-- on their square every tick, cannot die, every enemy builder order
-- refused. They are there because they own the pills and bases.
--
-- p0 runs cfg=TEST_GOAL_SAY=4: each goal change comes to the script in
-- chat (said to p2, which ignores it). p0 also runs
-- cfg=PILL_REPOSITION_ENABLED=false: with no memory and no ally to vote,
-- a fresh brain first moves our back pills #10 and #15 to the front.
--
-- Counted from the start, engine ticks:
--   kill: the first tick #7's armour is 9 or less (capturable);
--   cap: the tick #7 becomes ours;
--   left: the first goal after the kill that is not on base #7 (kind and
--     target), before the capture, dated by its brain tick x 2;
--   tank deaths.
-- PASS (the script verdict):
--   bug (capbase_off): p0 shot #7 to capturable, then started another goal
--     before #7 was ours.
--   fix (capbase_on): p0 shot #7 to capturable, #7 became ours before any
--     other goal started, and p0 did not die.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=9000 bots=0 ai=yesfull gametype=open
-- GATE: print2=BASE_KILL_LOCK_START,BASE_KILL_LOCK_HOLD

local TOKENS = "cfg=TEST_GOAL_SAY=4;cfg=PILL_REPOSITION_ENABLED=false"
local WANT   = "fix"          -- "bug" or "fix"
local TAG    = "CAPBASE"

local RUN_END = 8000                  -- engine ticks after the start (80 s)
local AFTER_LEFT = 1500               -- bug: watch 15 s more after p0 leaves
local AFTER_CAP = 1500                -- the goal chat lines come late: wait for them
local B7 = { n = 8, x = 140, y = 137 }   -- script n = g04 # + 1
local CAPTURABLE = 9                     -- engine MIN_ARMOUR_CAPTURE
local ENEMY = "preset=mast;cfg=TANK_COMBAT_ENABLED=false;noblitz"

-- g04 engine 39690. Script n = g04 # + 1. o = owner seat (p1's are p0's),
-- 255 = neutral.
local PILLS = {
  [0] = { x = 109, y = 121, o = 0, a = 15 }, { x = 122, y = 110, o = 0, a = 15 },
  { x = 121, y = 114, o = 0, a = 15 }, { x = 131, y = 134, o = 0, a = 13 },
  { x = 141, y = 126, o = 255, a = 14 }, { x = 141, y = 125, o = 255, a = 14 },
  { x = 128, y = 127, o = 3, a = 15 }, { x = 112, y = 132, o = 3, a = 15 },
  { x = 116, y = 116, o = 0, a = 14 }, { x = 122, y = 113, o = 255, a = 15 },
  { x = 123, y = 150, o = 0, a = 15 }, { x = 125, y = 143, o = 2, a = 15 },
  { x = 117, y = 122, o = 3, a = 15 }, { x = 119, y = 122, o = 3, a = 15 },
  { x = 125, y = 119, o = 3, a = 15 }, { x = 122, y = 148, o = 0, a = 15 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 3, 90, 90, 90 }, { 2, 44, 44, 44 }, { 2, 0, 0, 0 }, { 0, 15, 8, 20 },
  { 0, 56, 54, 90 }, { 0, 34, 71, 90 }, { 3, 90, 73, 90 }, { 3, 90, 47, 90 },
  { 2, 90, 90, 90 }, { 2, 90, 64, 90 }, { 2, 90, 90, 90 }, { 0, 77, 67, 90 },
  { 0, 31, 12, 36 }, { 0, 4, 4, 4 }, { 2, 79, 81, 90 }, { 0, 90, 90, 90 },
}
local TANKS = {
  [0] = { x = 135, y = 134, dir = 177, armour = 40, shells = 19, mines = 0, trees = 13, team = 1 },
  [2] = { x = 137, y = 112, dir = 64, armour = 40, shells = 40, mines = 0, trees = 0, team = 2 },
  [3] = { x = 126, y = 109, dir = 64, armour = 40, shells = 40, mines = 0, trees = 0, team = 2 },
}
local NAMES = { [0] = "HELM Monet", [2] = "MAST Jet Li", [3] = "MAST Jackie" }

local frame = 0
local spawned = {}
local phase = "setup"
local A = { start = nil, kill = nil, cap = nil, left = nil, left_to = nil, died = nil, goals = {},
            pos = nil, last_b7 = nil }

function on_choose_start(g, p) return (p % 4) + 1 end

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" and (n == 2 or n == 3) then return false end
  return nil
end

function can_build(g, p, action, x, y, n)
  if p == 2 or p == 3 then return false end
  return nil
end

function on_tank_killed(g, p, killer, cause, scripted)
  if phase ~= "run" or p ~= 0 or A.died then return end
  A.died = g.tick()
  local t = g.tank(0)
  g.log(string.format("%s_TANK_DIED t=%d (+%s) killer=%s cause=%s at=(%s,%s) kill=%s", TAG,
    g.tick(), rel(g.tick()), tostring(killer), tostring(cause), tostring(t and t.mx), tostring(t and t.my),
    rel(A.kill)))
end

function on_base_captured(g, n, old, new, scripted)
  if phase ~= "run" or scripted then return end
  g.log(string.format("%s_BASE_CAPTURED t=%d (+%s) #%d %s->%s", TAG, g.tick(), rel(g.tick()), n - 1,
    tostring(old), tostring(new)))
  if n == B7.n and new == 0 and not A.cap then A.cap = g.tick() end
end

-- "goalsay <brain tick>:<kind>:<target> ..." from p0.
function on_chat(g, p, text, scripted)
  if scripted or phase ~= "run" or p ~= 0 then return end
  if text:sub(1, 8) ~= "goalsay " then return end
  for bt, kind, tgt in text:gmatch("(%d+):([%w_]+):(%-?%d+)") do
    local key = kind .. "#" .. tgt
    g.log(string.format("%s_GOAL t=%d (+%s) brain t=%s %s kill=%s", TAG, g.tick(), rel(g.tick()), bt, key,
      rel(A.kill)))
    A.goals[#A.goals + 1] = key
    local on7 = (kind == "capture_base" or kind == "attack_base") and tonumber(tgt) == B7.n - 1
    -- The chat line comes some ticks after the brain's choice: date the
    -- goal by its brain tick (engine tick = 2 x brain tick).
    local et = 2 * tonumber(bt)
    if A.kill and et >= A.kill and not A.left and not on7 and (not A.cap or et < A.cap) then
      A.left, A.left_to = et, key
      g.log(string.format("%s_LEFT t=%d (+%s) to %s b7=%s heard=%d", TAG, et, rel(et), key,
        tostring(A.last_b7), g.tick()))
    end
  end
end

local function place(g, p)
  local s = TANKS[p]
  g.teleport(p, s.x, s.y, s.dir)
  g.set_boat(p, false); g.set_speed(p, 0)
end

local function hold_enemy(g)
  for _, p in ipairs({ 2, 3 }) do
    local t, s = g.tank(p), TANKS[p]
    if t and not t.dead and (t.mx ~= s.x or t.my ~= s.y) then
      g.teleport(p, s.x, s.y); g.set_speed(p, 0)
    end
  end
end

local function set_world(g)
  for i = 0, 15 do
    local s, n = PILLS[i], i + 1
    g.move_pill(n, s.x, s.y)
    if s.o == 255 then
      local ok, e = g.set_pill_owner(n)
      if not ok then g.log(TAG .. " set_pill_owner #" .. i .. " neutral refused: " .. tostring(e)) end
    else
      local ok, e = g.set_pill_owner(n, s.o)
      if not ok then g.log(TAG .. " set_pill_owner #" .. i .. " refused: " .. tostring(e)) end
    end
    g.set_pill_armour(n, s.a)
  end
  for i = 0, 15 do
    local b = BASES[i]
    g.set_base_owner(i + 1, b[1], true)
    g.set_base_stock(i + 1, b[2], b[3], b[4])
  end
end

local function spawn(g, p)
  spawned[p] = true
  local u, err = g.spawn_bot({ slot = p, name = NAMES[p], team = TANKS[p].team, start = (p % 4) + 1,
                               init = g.init_tokens(p == 0 and TOKENS or ENEMY) })
  if u == nil then g.log(TAG .. " spawn_bot(p" .. p .. ") failed: " .. tostring(err)) end
end

function on_tick(g, tick)
  frame = frame + 1
  for _, p in ipairs({ 2, 3 }) do
    if not spawned[p] and frame >= 2 * p then spawn(g, p) end
  end
  if frame <= 400 then
    for p, s in pairs(TANKS) do if spawned[p] then g.set_team(p, s.team) end end
  end
  for _, p in ipairs({ 2, 3 }) do if not g.tank(p) then return end end

  if phase == "setup" then
    if frame == 70 or frame == 140 then place(g, 2); place(g, 3) end
    if frame == 140 then
      for _, p in ipairs({ 2, 3 }) do
        local s = TANKS[p]
        g.set_stocks(p, { armour = s.armour, shells = s.shells, mines = s.mines, trees = s.trees })
      end
      set_world(g)
    end
    if frame >= 140 then hold_enemy(g) end
    if frame == 150 then spawn(g, 0); phase = "wait_p0" end
    return
  end
  hold_enemy(g)
  local m0 = g.tank(0)
  if not m0 then return end
  if phase == "wait_p0" then
    set_world(g)
    local s = TANKS[0]
    g.set_stocks(0, { armour = s.armour, shells = s.shells, mines = s.mines, trees = s.trees })
    place(g, 0)
    A.start = g.tick()
    local b = g.base(B7.n)
    g.log(string.format("%s_START t=%d frame=%d #7=(%d,%d) o%s a%d p0=(%d,%d) arm=%d sh=%d tokens=%s want=%s",
      TAG, A.start, frame, b.x, b.y, tostring(b.owner), b.armour, s.x, s.y, s.armour, s.shells, TOKENS, WANT))
    phase = "run"
    return
  end

  local rt = tick - A.start
  local b = g.base(B7.n)
  if b then
    if b.armour ~= A.last_b7 then
      g.log(string.format("%s_B7 +%d armour=%d owner=%s p0=(%d,%d) sh=%d", TAG, rt, b.armour,
        tostring(b.owner), m0.mx, m0.my, m0.shells))
      A.last_b7 = b.armour
    end
    if not A.kill and b.owner ~= 0 and b.armour <= CAPTURABLE then
      A.kill = tick
      g.log(string.format("%s_KILL t=%d (+%d) armour=%d p0=(%d,%d) sh=%d", TAG, tick, rt, b.armour,
        m0.mx, m0.my, m0.shells))
    end
    if not A.cap and b.owner == 0 and A.kill then A.cap = tick end
  end
  if not A.died and not m0.dead then
    local key = m0.mx * 256 + m0.my
    if key ~= A.pos then
      A.pos = key
      g.log(string.format("%s_POS +%d (%d,%d) arm=%d sh=%d trees=%d", TAG, rt, m0.mx, m0.my,
        m0.armour, m0.shells, m0.trees))
    end
  end
  local done = A.died or rt >= RUN_END or (A.cap and tick - A.cap >= AFTER_CAP)
    or (WANT == "bug" and A.left and tick - A.left >= AFTER_LEFT)
  if done then
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("kill=%s cap=%s left=%s to=%s died=%s goals=%s tokens=%s",
    rel(A.kill), rel(A.cap), rel(A.left), tostring(A.left_to), rel(A.died),
    table.concat(A.goals, ","), TOKENS)
  g.log(TAG .. "_RESULT " .. s)
  if not A.kill then return false, "base #7 never capturable; " .. s end
  if WANT == "fix" then
    if A.died then return false, "tank died; " .. s end
    if A.left and (not A.cap or A.left < A.cap) then return false, "left #7 before the capture; " .. s end
    if not A.cap then return false, "#7 not captured; " .. s end
    return true, s
  end
  if not A.left then return false, "p0 did not leave #7 (bug not shown); " .. s end
  if A.cap and A.cap < A.left then return false, "#7 captured first (bug not shown); " .. s end
  return true, s
end
