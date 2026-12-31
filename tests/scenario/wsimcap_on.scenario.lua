-- wsimcap_on -- the capture sims with the REFIT knobs on (the AFTER run).
-- REFIT pair wsimcap_off / wsimcap_on (2026-12-16).
--
-- Andrew, Dec 16 2026, on the capture world sim: "that's literally worse
-- than no simulation. can you fix it? that needs a refit".
--
-- THE CASE, hvm16 g02 (seed 12149102, Chew Toy 3 Corners, HELM p0-1 vs
-- MAST p2-3), debug series 20261215_163028_1_hvm16_g02chew_L_part2of27,
-- p0 at brain t=7751 (engine 15502), tank at (135,137), armour 40:
--   CAPTURE_ROUTE pill#11 dest=(128,142) ... wsim dmg=18
--   CAPTURE_ROUTE_EXIT pill#11 onto=(127,141) exit=8sq/0t/0dmg
--   CAPTURE_FREE pill@(127,141) no_arrival into_dmg=18 arm=40 arrived=false
--   FINAL_SCORES: capture_pill@127,141 235.6 (wsim 195) loses to
--   defend_pill@131,140 59.1. p0 never takes the two dead pills #11
--   (127,141) and #3 (127,142).
-- The sim tank never arrives. The sim leaves our own live pills out of its
-- world, so our pill #12 (131,140) is an open square to it. A shell push
-- moves the sim tank off its route, it then aims straight at the next
-- waypoint through #12's square and crawls there until the sim ends.
-- The engine treats a live pill as solid (src/bolo/tank.c). The real tank
-- re-plans every tick and drives round #12. The capture sims also start at
-- full speed with no turning.
--
-- THE MAP, maps/wsimcap_off.map (the _on map is the same file), is g02's
-- whole field at engine 15600 (brain 7800) from the series' brainrec.btr.
-- Pill #13 (in p1's tank) is on (130,134) in the map file only and is handed
-- to p1 at once.
--
-- THE STATE (engine 15600): every pill's square, owner, armour and fire
-- interval (#0 56, #10 57, #4 70, #12 75, #6 6, every other live pill
-- 100); every base's owner and stock. p0 (HELM GoalHunter, fresh brain, no
-- forced goal) at (135,137) dir 113, armour 40, shells 26, mines 0,
-- trees 13, no pill, builder in the tank.
--
-- THE OTHER TANKS p1 (ours, (143,126)), p2 ((109,142)) and p3
-- ((125,126)) run the idle brain, never fire, are put back on their square
-- every tick and cannot die. Every builder order of theirs is refused.
--
-- PASS (the script verdict), within RUN_END engine ticks of the start:
--   bug (wsimcap_off): p0 picks up neither #11 nor #3.
--   fix (wsimcap_on): p0 picks up BOTH #11 and #3 and is alive at the
--   second pickup (Andrew, Dec 16: "he's got to get both").
-- The GATE print2 lines tie the verdict to the sim: the BEFORE run must
-- log CAPTURE_FREE no_arrival for one of the two pills; the AFTER run must
-- not.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=12000 bots=0 ai=yesfull gametype=open seed=12149102
-- GATE: print2_not=CAPTURE_FREE\st=\d+\spill@\(127.14[12]\)\sno_arrival

local TOKENS = "cfg=WSIM_OWN_PILLS_SOLID=true;cfg=WSIM_CAPTURE_REAL_MOTION=true;cfg=WSIM_CAPTURE_EXIT_MULT=2;cfg=CAPTURE_FREE_PILL_CAP_TOTAL=true;cfg=CAPTURE_FREE_PILL_CLUSTER_TICKS=true;cfg=CAPTURE_FREE_NO_BUILDER_TRIPS=true"
local WANT   = "fix"          -- "bug" or "fix"
local TAG    = "WSIMCAP"

local RUN_END = 3000          -- engine ticks after the start (30 s)
local AFTER_PICK = 200        -- watch 2 s more once p0 is clear (below)
-- "Clear" (Andrew, Dec 16: watch until the last shell lands): after the
-- second pickup, p0 is outside PILLBOX_FIRE_DISTANCE (8.375 squares) of
-- every live pill not on its team and no shell is in the air. The run ends
-- AFTER_PICK ticks after p0 is first clear, or at RUN_END.
local FIRE_DIST = 8.375 * 256  -- world units, pillbox.h PILLBOX_FIRE_DISTANCE
local START_SPEED = 8          -- g02 p0 speed at brain 7751 (DEFEND_STAY, creeping)
-- Warm-up: p0 is held on its start square for WARM_TICKS while pills #0
-- and #10 take two hits each (their armour is set 15, 14, then 13). The
-- brain's pill anger comes only from the hits it saw (world.lua
-- PILL_ANGER_BUMP); in g02 p0 had watched these two pills being shot.
-- The hold is short on purpose: a tank held on one square looks stuck to
-- the brain (steering STUCK_TICKS 100, init.lua stuck_for 150 brain ticks),
-- and a 300-tick hold made STUCK_BLOCK blacklist #3 before the start. The
-- hold is 150 engine ticks (75 brain), the hits come at 20 and 50, so the
-- last hit is 100 engine ticks before the start as before. p0's builder
-- orders are refused until the start: in g02 the builder is in the tank.
-- Then the world, the engine anger and p0's stocks are set again and the
-- run starts.
local WARM_TICKS = 150
local ANGRY = { 0, 10 }
local TARGET = { [3] = true, [11] = true }   -- g02 pill numbers

-- g02 engine 15600. Index = g02 pill #. o = owner seat, 255 = neutral.
-- s = fire interval (engine speed; 100 = calm). c = the seat carrying it.
local PILLS = {
  [0] = { x = 123, y = 139, o = 2, a = 13, s = 56 },
  { x = 125, y = 132, o = 3, a = 14 }, { x = 133, y = 128, o = 3, a = 15 },
  { x = 127, y = 142, o = 2, a = 0 },  { x = 133, y = 132, o = 0, a = 14, s = 70 },
  { x = 134, y = 136, o = 0, a = 15 }, { x = 144, y = 121, o = 0, a = 8, s = 6 },
  { x = 126, y = 111, o = 255, a = 14 }, { x = 125, y = 111, o = 255, a = 12 },
  { x = 122, y = 113, o = 255, a = 15 }, { x = 126, y = 141, o = 255, a = 13, s = 57 },
  { x = 127, y = 141, o = 255, a = 0 },  { x = 131, y = 140, o = 1, a = 14, s = 75 },
  { x = 130, y = 134, o = 1, a = 0, c = 1 }, { x = 132, y = 119, o = 255, a = 15 },
  { x = 125, y = 121, o = 3, a = 15 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 0, 84, 69, 90 }, { 1, 90, 90, 90 }, { 3, 79, 76, 90 }, { 2, 71, 69, 90 },
  { 2, 90, 88, 90 }, { 2, 49, 82, 90 }, { 1, 66, 36, 74 }, { 1, 90, 90, 90 },
  { 0, 90, 90, 90 }, { 0, 60, 85, 90 }, { 0, 90, 90, 90 }, { 3, 90, 90, 90 },
  { 3, 90, 90, 90 }, { 1, 89, 90, 90 }, { 0, 90, 90, 90 }, { 3, 90, 90, 90 },
}
local TANKS = {
  [0] = { x = 135, y = 137, dir = 113, team = 1 },
  [1] = { x = 143, y = 126, dir = 0, team = 1 },
  [2] = { x = 109, y = 142, dir = 0, team = 2 },
  [3] = { x = 125, y = 126, dir = 0, team = 2 },
}

local frame, phase, spawned = 0, "setup", {}
local A = { start = nil, pos = nil, pick = nil, pick_n = nil, picks = {}, died = nil, hits = 0, dmg = 0 }

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

function on_choose_start(g, p) return (p % 4) + 1 end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" and n ~= 0 then return false end
  if kind == "tank" and n == 0 and phase ~= "run" then return false end
  return nil
end

function can_build(g, p, action, x, y, n)
  if p ~= 0 then return false end
  if phase ~= "run" then return false end
  return nil
end

-- on_tank_hit is not in the compat prelude's hook list, so it takes the
-- host's own arguments (no `game` first) and uses the global `game`.
function on_tank_hit(victim, attacker, cause, amount, pill, scripted)
  local g = game
  if victim ~= 0 or phase ~= "run" then return end
  local t = g.tank(0)
  A.hits = A.hits + 1
  A.dmg = A.dmg + (amount or 0)
  g.log(string.format("%s_HIT t=%d (+%s) pill=%s amount=%s armour=%s at=(%s,%s)", TAG, g.tick(),
    rel(g.tick()), tostring(pill and (pill - 1)), tostring(amount), tostring(t and t.armour),
    tostring(t and t.mx), tostring(t and t.my)))
end

function on_tank_killed(g, p, killer, cause, scripted)
  if phase ~= "run" or p ~= 0 or A.died then return end
  A.died = g.tick()
  g.log(string.format("%s_TANK_DIED t=%d (+%s) cause=%s", TAG, g.tick(), rel(g.tick()), tostring(cause)))
end

function on_pill_picked_up(g, n, p, scripted)
  if scripted or p ~= 0 or phase ~= "run" then return end
  local t = g.tank(0)
  A.picks[#A.picks + 1] = n - 1
  g.log(string.format("%s_PICKUP t=%d (+%s) pill #%d armour=%s carry=%s", TAG, g.tick(), rel(g.tick()),
    n - 1, tostring(t and t.armour), tostring(t and t.pills)))
  if TARGET[n - 1] and not A.pick then A.pick, A.pick_n = g.tick(), n - 1
  elseif TARGET[n - 1] and A.pick_n ~= n - 1 and not A.pick2 then A.pick2, A.pick2_n = g.tick(), n - 1 end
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

local function set_anger(g)
  for i = 0, 15 do
    local s = PILLS[i]
    if s.a > 0 then
      local ok, e = g.set_pill_speed(i + 1, s.s or 100)
      if not ok then g.log(TAG .. " set_pill_speed #" .. i .. " refused: " .. tostring(e)) end
    end
  end
end

local function hold(g, p)
  local t, s = g.tank(p), TANKS[p]
  if t and not t.dead and (t.mx ~= s.x or t.my ~= s.y) then
    g.teleport(p, s.x, s.y, s.dir); g.set_speed(p, 0)
  end
end

function on_tick(g, tick)
  frame = frame + 1
  for _, p in ipairs({ 1, 2, 3 }) do
    if not spawned[p] and frame >= 2 * p then
      spawned[p] = true
      g.spawn_bot{ slot = p, name = "held p" .. p, brain = "idle", team = TANKS[p].team, start = (p % 4) + 1 }
    end
  end
  for _, p in ipairs({ 1, 2, 3 }) do if not g.tank(p) then return end end
  if phase == "setup" then
    if frame >= 20 then for _, p in ipairs({ 1, 2, 3 }) do hold(g, p) end end
    if frame == 30 then set_world(g) end
    if frame == 40 then
      spawned[0] = true
      local u, err = g.spawn_bot{ slot = 0, name = "HELM p0", team = 1, start = 1,
                                  init = g.init_tokens(TOKENS) }
      if u == nil then g.log(TAG .. " spawn_bot(p0) failed: " .. tostring(err)) end
      phase = "wait_p0"
    end
    return
  end
  for _, p in ipairs({ 1, 2, 3 }) do hold(g, p) end
  local m0 = g.tank(0)
  if not m0 then return end
  if phase == "wait_p0" then
    set_world(g)
    set_anger(g)
    local s = TANKS[0]
    g.teleport(0, s.x, s.y, s.dir); g.set_speed(0, 0)
    g.set_stocks(0, { armour = 40, shells = 26, mines = 0, trees = 13 })
    for _, i in ipairs(ANGRY) do g.set_pill_armour(i + 1, 15) end
    A.warm = g.tick()
    g.log(string.format("%s_WARM t=%d p0 held on (%d,%d) for %d", TAG, A.warm, s.x, s.y, WARM_TICKS))
    phase = "warm"
    return
  end
  if phase == "warm" then
    local s = TANKS[0]
    if m0.mx ~= s.x or m0.my ~= s.y then g.teleport(0, s.x, s.y, s.dir); g.set_speed(0, 0) end
    local w = tick - A.warm
    if w == 20 or w == 50 then
      for _, i in ipairs(ANGRY) do g.set_pill_armour(i + 1, w == 20 and 14 or 13) end
    end
    if w < WARM_TICKS then return end
    set_world(g)
    local s = TANKS[0]
    g.teleport(0, s.x, s.y, s.dir); g.set_speed(0, START_SPEED)
    g.set_stocks(0, { armour = 40, shells = 26, mines = 0, trees = 13 })
    set_anger(g)
    A.start = g.tick()
    local s0, s10 = g.pill(1), g.pill(11)
    g.log(string.format("%s_START t=%d p0=(%d,%d) arm=40 carry=%s #0 speed=%s #10 speed=%s want=%s",
      TAG, A.start, s.x, s.y, tostring(m0.pills), tostring(s0 and s0.speed), tostring(s10 and s10.speed), WANT))
    phase = "run"
    return
  end
  if phase ~= "run" then return end
  local rt = tick - A.start
  if not A.died and not m0.dead then
    local key = m0.mx * 256 + m0.my
    if key ~= A.pos then
      A.pos = key
      g.log(string.format("%s_POS +%d (%d,%d) arm=%d", TAG, rt, m0.mx, m0.my, m0.armour))
    end
  end
  if A.pick2 and not A.clear and not A.died and not m0.dead then
    local near = nil
    for n = 1, 16 do
      local p = g.pill(n)
      if p and p.armour > 0 and not p.in_tank and p.owner ~= 0 and p.owner ~= 1 then
        local dx, dy = p.x * 256 + 128 - m0.wx, p.y * 256 + 128 - m0.wy
        if dx * dx + dy * dy <= FIRE_DIST * FIRE_DIST then near = n - 1; break end
      end
    end
    local sh = g.shells()
    if not near and #sh == 0 then
      A.clear = tick
      g.log(string.format("%s_CLEAR t=%d (+%d) p0 out of every pill's range, no shell in the air, at=(%d,%d) arm=%d",
        TAG, tick, rt, m0.mx, m0.my, m0.armour))
    end
  end
  local done = rt >= RUN_END or (A.clear and tick - A.clear >= AFTER_PICK) or (A.died and tick - A.died >= 100)
  if done then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("pick=%s #%s pick2=%s #%s picks=%s died=%s hits=%d dmg=%d", rel(A.pick),
    tostring(A.pick_n), rel(A.pick2), tostring(A.pick2_n), table.concat(A.picks, ","), rel(A.died),
    A.hits, A.dmg)
  g.log(string.format("%s_END t=%d (+%s)", TAG, g.tick(), rel(g.tick())))
  g.log(TAG .. "_RESULT " .. s)
  if WANT == "fix" then
    if not A.pick then return false, "p0 took neither #11 nor #3; " .. s end
    if not A.pick2 then return false, "p0 took only #" .. A.pick_n .. "; " .. s end
    if A.died and A.died <= A.pick2 then return false, "p0 died first; " .. s end
    return true, s
  end
  if A.pick then return false, "p0 took #" .. A.pick_n .. " (bug not shown); " .. s end
  return true, s
end
