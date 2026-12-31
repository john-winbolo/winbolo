-- refit_inflight_g45_on -- HELM defaults: no new shot while our shell in the air already lands on
--   the man's pill square (LGM_FIRE_INFLIGHT_HOLD).
-- REFIT pair refit_inflight_g45_off / refit_inflight_g45_on (2026-12-16).
--
-- Andrew, Dec 16 2026, on hvm19 g45 part 11, p1 brain 54939: "he angered
-- the pill that had the lgm and lost an easy 2 dead pills".
--
-- THE CASE, g45 from brain 54800 (engine 109600). MAST p3 (arm 5) sits on
-- (152,142) carrying pills #5, #9 and #12. His builder takes #12 out and
-- builds it on (153,143). p1 (HELM) kills p3; #5 and #9 drop dead on
-- (152,142) and (152,141), next to the new live enemy pill #12. p3's
-- builder stays on #12's square (his tank is dead). p1 shoots him there.
-- The first shell that lands kills him and hits #12. The shells p1 fired
-- after that one, while it was still in the air, only hit #12: the pill
-- gets angry and kills p1 (arm 10) beside the 2 dead pills. In g45 MAST p2
-- took both later (brain 55548 and 55571).
--
-- THE MAP, maps/refit_inflight_g45_on.map (the pair's maps are the same file), is g45's
-- whole field at engine 109600 (brain 54800) from the series' brainrec.btr
-- (debug series 20261216_142043_1_hvm19g45bcb_HELMp01_L part 11, Bobs
-- Country Bunker, seed 12149145, HELM p0-1 vs MAST p2-3).
--
-- THE STATE (engine 109600): every pill's square, owner and armour; every
-- base's owner and stock. No pill anger is set: every pill fires at the
-- engine's own calm rate. p1 (HELM GoalHunter, fresh brain) starts on
-- (146,145) dir 39, armour 10, shells 27, mines 19, trees 8,
-- builder in the tank.
--
-- STAGING. p0 (ours) and p2 run the idle brain, never fire, are put back on
-- their square every tick and cannot die. p3 runs the idle brain on
-- (152,142) with armour 5. At the start he carries #12 only, and his
-- builder is ordered to build a pill on (153,143) (as in g45). Once the
-- builder is out, #5 and #9 go into p3's tank and p3 is killed (staged,
-- credited to p1, as p1 killed him in g45), so #5 and #9 drop dead. p3
-- does not respawn (can_respawn false), so his builder waits on #12's
-- square as in g45. p1's builder works; every other builder order is refused.
--
-- PASS (the script verdict), within RUN_END engine ticks of the start:
--   bug (refit_inflight_g45_off): after p3's builder dies, a p1 shell still
--     hits #12 (a wasted shell), and p1 does not pick up both #5 and #9.
--   fix (refit_inflight_g45_on): no p1 shell hits #12 after p3's builder
--     dies, p1 picks up #5 and #9, and p1 does not die.
--     The run ends 200 ticks after the second pickup. Run longer (2026-12-28),
--     p1 also places #5, then #12 kills it 230 ticks after that pickup. The
--     shell that kills p3's builder on #12's square also angers #12. Andrew
--     saw the video and accepts this trade.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=4000 bots=0 ai=yesfull gametype=open seed=12149145
-- GATE: print2=CAPTURE_LGM_HUNT,LGM_FIRE_INFLIGHT_HOLD.t=

local TOKENS = ""
local WANT   = "fix"          -- "bug", "fix" or "explore"
local TAG    = "INFLIGHT"

local RUN_END = 3000          -- engine ticks after the start
local NEWPILL = 12                 -- g45 pill #12, built by p3's builder
local NEWSQ   = { x = 153, y = 143 }
local DEAD    = { 5, 9 }           -- g45 dead pills p3 drops

-- g45 engine 109600. Index = g45 pill #. o = owner seat, 255 = neutral.
-- c = the seat carrying it.
local PILLS = {
  [0] = { x = 143, y = 135, o = 3, a = 13 },
  [1] = { x = 128, y = 133, o = 1, a = 15 },
  [2] = { x = 142, y = 146, o = 1, a = 15 },
  [3] = { x = 141, y = 135, o = 1, a = 15 },
  [4] = { x = 133, y = 119, o = 3, a = 15 },
  [5] = { x = 148, y = 137, o = 3, a = 0, c = 3 },
  [6] = { x = 117, y = 145, o = 1, a = 15 },
  [7] = { x = 137, y = 137, o = 0, a = 15 },
  [8] = { x = 130, y = 130, o = 3, a = 0 },
  [9] = { x = 137, y = 107, o = 3, a = 0, c = 3 },
  [10] = { x = 148, y = 134, o = 2, a = 15 },
  [11] = { x = 140, y = 137, o = 3, a = 15 },
  [12] = { x = 151, y = 141, o = 3, a = 0, c = 3 },
  [13] = { x = 135, y = 144, o = 0, a = 15 },
  [14] = { x = 130, y = 134, o = 0, a = 15 },
  [15] = { x = 144, y = 129, o = 3, a = 15 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 0, 90, 90, 90 },
  [1] = { 3, 40, 8, 73 },
  [2] = { 3, 52, 34, 88 },
  [3] = { 3, 0, 0, 0 },
  [4] = { 2, 4, 4, 4 },
  [5] = { 3, 90, 64, 90 },
  [6] = { 3, 90, 90, 90 },
  [7] = { 1, 90, 62, 90 },
  [8] = { 1, 90, 39, 79 },
  [9] = { 3, 90, 90, 90 },
  [10] = { 3, 90, 90, 90 },
  [11] = { 2, 90, 90, 90 },
  [12] = { 2, 90, 90, 90 },
  [13] = { 2, 90, 90, 90 },
  [14] = { 3, 90, 75, 90 },
  [15] = { 0, 59, 10, 64 },
}
local TANKS = {
  [0] = { x = 128, y = 131, dir = 35, team = 1 },
  [1] = { x = 146, y = 145, dir = 39, team = 1 },
  [2] = { x = 137, y = 123, dir = 254, team = 2 },
  [3] = { x = 152, y = 142, dir = 242, team = 2 },
}
local P1 = { armour = 10, shells = 27, mines = 19, trees = 8 }
local P3_ARMOUR = 5

local frame, phase, spawned = 0, "setup", {}
local A = { start = nil, pos = nil, hits = 0, dmg = 0, died = nil, p3died = nil, mandied = nil,
            placed = nil, picks = {}, parm = nil, newhits = 0, late = 0, sh = nil, shots = {},
            given = false, ordered = false }

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

function on_choose_start(g, p) return (p % 4) + 1 end

function can_die(g, kind, n, killer, cause, pill)
  if phase ~= "run" then
    if kind == "tank" or kind == "builder" then return false end
    return nil
  end
  if kind == "tank" and (n == 0 or n == 2) then return false end
  return nil
end

function can_respawn(g, p)
  if p == 3 then return false end
  return nil
end

-- p1's builder works; p3's builder gets the scripted pill order only.
function can_build(g, p, action, x, y, n)
  if p == 1 and phase == "run" then return nil end
  if p == 3 and action == "pill" and x == NEWSQ.x and y == NEWSQ.y then return nil end
  return false
end

-- on_tank_hit is not in the compat prelude's hook list, so it takes the
-- host's own arguments (no `game` first) and uses the global `game`.
function on_tank_hit(victim, attacker, cause, amount, pill, scripted)
  local g = game
  if victim ~= 1 or phase ~= "run" then return end
  local t = g.tank(1)
  A.hits = A.hits + 1
  A.dmg = A.dmg + (amount or 0)
  g.log(string.format("%s_HIT t=%d (+%s) pill=%s amount=%s armour=%s at=(%s,%s)", TAG, g.tick(),
    rel(g.tick()), tostring(pill and (pill - 1)), tostring(amount), tostring(t and t.armour),
    tostring(t and t.mx), tostring(t and t.my)))
end

function on_tank_killed(g, p, killer, cause, scripted)
  if phase ~= "run" then return end
  if p == 3 and not A.p3died then
    A.p3died = g.tick()
    g.log(string.format("%s_P3_DIED t=%d (+%s) killer=%s cause=%s", TAG, g.tick(), rel(g.tick()),
      tostring(killer), tostring(cause)))
  elseif p == 1 and not A.died then
    A.died = g.tick()
    g.log(string.format("%s_TANK_DIED t=%d (+%s) cause=%s", TAG, g.tick(), rel(g.tick()), tostring(cause)))
  end
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if phase ~= "run" or p ~= 3 or A.mandied then return end
  A.mandied = g.tick()
  g.log(string.format("%s_P3_BUILDER_DIED t=%d (+%s) killer=%s at=(%s,%s)", TAG, g.tick(),
    rel(g.tick()), tostring(killer), tostring(mx), tostring(my)))
end

function on_pill_placed(g, n, p, armour, scripted)
  if phase ~= "run" then return end
  local pl = g.pill(n)
  g.log(string.format("%s_PLACED t=%d (+%s) pill #%d by p%s armour=%s at=(%s,%s)", TAG, g.tick(),
    rel(g.tick()), n - 1, tostring(p), tostring(armour), tostring(pl and pl.x), tostring(pl and pl.y)))
  if n - 1 == NEWPILL and not A.placed then A.placed = g.tick() end
end

function on_pill_picked_up(g, n, p, scripted)
  if scripted or phase ~= "run" then return end
  g.log(string.format("%s_PICKUP t=%d (+%s) pill #%d by p%d", TAG, g.tick(), rel(g.tick()), n - 1, p))
  if p == 1 then A.picks[n - 1] = A.picks[n - 1] or g.tick() end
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
      -- p3's pills go in later (staging); other carried pills go in now.
      if s.c ~= nil and s.c ~= 3 and g.tank(s.c) then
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

local function hold(g, p)
  local t, s = g.tank(p), TANKS[p]
  if t and not t.dead and (t.mx ~= s.x or t.my ~= s.y) then
    g.teleport(p, s.x, s.y, s.dir); g.set_speed(p, 0)
  end
end

local function give(g, p, i)
  local ok, e = g.give_pill(p, i + 1)
  if not ok then g.log(TAG .. " give_pill #" .. i .. " refused: " .. tostring(e)) end
end

function on_tick(g, tick)
  frame = frame + 1
  for _, p in ipairs({ 0, 2, 3 }) do
    if not spawned[p] and frame >= 2 * (p + 1) then
      spawned[p] = true
      g.spawn_bot{ slot = p, name = "held p" .. p, brain = "idle", team = TANKS[p].team, start = (p % 4) + 1 }
    end
  end
  for _, p in ipairs({ 0, 2, 3 }) do if not g.tank(p) then return end end
  if phase == "setup" then
    if frame >= 20 then for _, p in ipairs({ 0, 2, 3 }) do hold(g, p) end end
    if frame == 30 then set_world(g) end
    if frame == 40 then
      spawned[1] = true
      local u, err = g.spawn_bot{ slot = 1, name = "HELM p1", team = 1, start = 2,
                                  init = g.init_tokens(TOKENS) }
      if u == nil then g.log(TAG .. " spawn_bot(p1) failed: " .. tostring(err)) end
      phase = "wait_p1"
    end
    return
  end
  local m1 = g.tank(1)
  if phase == "wait_p1" then
    for _, p in ipairs({ 0, 2, 3 }) do hold(g, p) end
    if not m1 then return end
    set_world(g)
    local s = TANKS[1]
    g.teleport(1, s.x, s.y, s.dir); g.set_speed(1, 0)
    g.set_stocks(1, P1)
    g.set_stocks(3, { armour = P3_ARMOUR })
    give(g, 3, NEWPILL)
    local ok, e = g.builder_order(3, "pill", NEWSQ.x, NEWSQ.y)
    if not ok then g.log(TAG .. " builder_order(p3) refused: " .. tostring(e)) end
    A.start = g.tick()
    A.sh = P1.shells
    g.log(string.format("%s_START t=%d p1=(%d,%d) arm=%d sh=%d tr=%d want=%s", TAG, A.start, s.x, s.y,
      P1.armour, P1.shells, P1.trees, WANT))
    phase = "run"
    return
  end
  if phase ~= "run" then return end
  for _, p in ipairs({ 0, 2 }) do hold(g, p) end
  if not A.p3died then hold(g, 3) end
  local rt = tick - A.start
  -- p3's builder is out with #12: the dead-to-be pills go into his tank.
  if not A.given then
    local b = g.builder(3)
    if b and b.state ~= "in_tank" then
      A.given = true
      for _, i in ipairs(DEAD) do give(g, 3, i) end
      -- In g45 p1 killed p3 (arm 0) just after his builder left with #12.
      -- The held p3 does not fight, so p1 has no reason to; the kill is
      -- staged, credited to p1. #5 and #9 drop dead beside (152,142).
      local okk, ek = g.kill_tank(3, 1)
      if not okk then g.log(TAG .. " kill_tank(p3) refused: " .. tostring(ek)) end
      g.log(string.format("%s_P3_LOADED t=%d (+%d) builder=%s at=(%s,%s)", TAG, tick, rt, tostring(b.state),
        tostring(b.mx), tostring(b.my)))
    end
  end
  if m1 and not A.died and not m1.dead then
    local key = m1.mx * 256 + m1.my
    if key ~= A.pos then
      A.pos = key
      g.log(string.format("%s_POS +%d (%d,%d) arm=%d sh=%d", TAG, rt, m1.mx, m1.my, m1.armour, m1.shells))
    end
    if m1.shells < (A.sh or m1.shells) then
      A.shots[#A.shots + 1] = tick
      local b = g.builder(3)
      g.log(string.format("%s_P1_SHOT t=%d (+%d) at=(%d,%d) p3_builder=%s", TAG, tick, rt, m1.mx, m1.my,
        b and string.format("%s(%s,%s)", tostring(b.state), tostring(b.mx), tostring(b.my)) or "-"))
    end
    A.sh = m1.shells
  end
  local np = g.pill(NEWPILL + 1)
  local parm = np and (np.in_tank and -1 or np.armour) or -2
  if A.parm and parm >= 0 and A.parm >= 0 and parm < A.parm then
    A.newhits = A.newhits + (A.parm - parm)
    -- The shell that kills the builder lands on #12 in the same tick; it
    -- is not counted. A later hit is a wasted shell that only angers #12.
    local after = A.mandied ~= nil and tick > A.mandied
    if after then A.late = A.late + (A.parm - parm) end
    g.log(string.format("%s_PILL12_HIT t=%d (+%d) armour=%d after_builder_died=%s", TAG, tick, rt, parm,
      tostring(after)))
  elseif parm ~= A.parm then
    g.log(string.format("%s_PILL12 t=%d (+%d) armour=%d", TAG, tick, rt, parm))
  end
  A.parm = parm
  local both = A.picks[DEAD[1]] and A.picks[DEAD[2]]
  local done = rt >= RUN_END or (both and tick - math.max(A.picks[DEAD[1]], A.picks[DEAD[2]]) >= 200)
               or (A.died and tick - A.died >= 100)
  if done then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local both = A.picks[DEAD[1]] and A.picks[DEAD[2]]
  local s = string.format("p3died=%s mandied=%s placed=%s shots=%d hits12=%d late=%d pick5=%s pick9=%s died=%s hits=%d dmg=%d",
    rel(A.p3died), rel(A.mandied), rel(A.placed), #A.shots, A.newhits, A.late, rel(A.picks[DEAD[1]]),
    rel(A.picks[DEAD[2]]), rel(A.died), A.hits, A.dmg)
  g.log(string.format("%s_END t=%d (+%s)", TAG, g.tick(), rel(g.tick())))
  g.log(TAG .. "_RESULT " .. s)
  if WANT == "explore" then return true, "explore; " .. s end
  if not A.mandied then return false, "p3's builder did not die (case not staged); " .. s end
  if WANT == "fix" then
    if A.late > 0 then return false, "a p1 shell hit #12 after the builder died; " .. s end
    if A.died then return false, "p1 died; " .. s end
    if not both then return false, "p1 did not pick up both dead pills; " .. s end
    return true, s
  end
  if A.late == 0 then return false, "no p1 shell hit #12 after the builder died (bug not shown); " .. s end
  if both then return false, "p1 picked up both dead pills (loss not shown); " .. s end
  return true, s
end
