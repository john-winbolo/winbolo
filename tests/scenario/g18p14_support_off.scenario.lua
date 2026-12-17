-- g18p14_support_off -- DEFEND_DEAD_SUPPORT and DEFEND_SWEEP_HEAT false for p0-1; DEFEND_DEAD_PILL,
-- CAPTURE_OWN_DEAD_NO_INTERCEPT and BUILDER_POOL_PLACE_NODISPATCH_IDLE on in both runs.
-- REFIT video pair g18p14_support_off / g18p14_support_on (2026-12-14):
--   DEFEND_DEAD_SUPPORT: the dead-pill defend wins over placement and REPO,
--     stays at the defend stay spot, heats neighbours, places a support
--     pill (PLACE_DEAD_SUPPORT), heats it 4 shots and repairs it.
--   DEFEND_SWEEP_HEAT: a fast enemy run at our dead pill heats the live
--     pill that covers the run-in best (SWEEP_HEAT).
-- Start: g18 brain t=10050.
-- Earlier pair (same map and state): g18p14_refit_off / _on.
--
-- THE CASE, hvm9 g18 (DH-Oil Rig Corners, seed 12139118), HELM p0-1 vs
-- MAST p2-3, debug session 20261213_213727_1_hvm9_g18_oil_HELM_L_part2of19:
--   brain t=10019..10105: p3 and p2 shoot our pill #14 (126,136) dead while
--   p1 (carrying 2 pills) runs flee_to_base away from it. #14 is dead at
--   t=10105; p3 drives in and picks it up at t=10331. HELM never goes back.
--
-- THE MAP, maps/g18p14_support_off.map (copied from g18p14_refit_on.map), is
-- g18's whole field at engine tick 20100 (brain t=10050) from the session's
-- brainrec.btr: terrain with its walls, roads and cut forest; the 16 pills
-- and 16 bases in g18's order; the 4 starts. Made with btr_state.py +
-- g066_map.py (gh_util_tests/tools, not in the tree). Its terrain midpoint
-- is (126,126): no recentre.
--
-- THE STATE, set by this script from the same frame (btr + player jsonl):
-- every pill's owner and armour, the carried pills, every base's owner and
-- stocks, each tank's square, facing and stocks:
--   #14 (126,136) ours (p1), armour 10: p3 and p2 have hit it 5 times
--   p0 (ours)  (137,122) HELM, a25 s18 m11 t6, carries #0 #5 #13
--   p1 (ours)  (131,128) HELM, a30 s9 m0 t9, carries #8 #9
--   p2 (enemy) (122,142) preset=mast, a40 s16 m0 t22, carries #15
--   p3 (enemy) (131,141) preset=mast, a35 s23 m0 t20
-- Nothing is scripted after the start: no pill anger, health or damage.
--
-- NOT COPIED: what each brain remembers (all start fresh); positions inside
-- a square; tank speeds (all start still); pill anger; the builders of p0
-- and p1, which were out walking back to their tanks in g18 (here both
-- start in the tank); the game clock (g18 was about 3 min 21 s in).
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min). The arena start (+0) is
-- g18's brain t=10050 (#14 died at g18 t=10105, 55 brain ticks later).
--
-- RESULT (logged, G18P14_RESULT): #14's armour and owner over time, its
-- death, who picked it up, tank deaths. The dead-pill decisions are print2
-- lines in the debug session (DEFEND_DEAD, DEFEND_DEAD_END).
-- PASS = #14 is never taken by an enemy through RUN_END.
-- This BEFORE run is meant to lose #14 (the enemy takes it), so it FAILs.
--
-- GATE: ticks=9600 bots=0 ai=yesfull gametype=tournament
-- GATE: print2_not=DEFEND_DEAD_SUPPORT\st=
-- GATE: skip=video arena (knob on/off pair), not a gate test; run alone with --only g18p14_support_off --run-skipped

local TOKENS = "cfg=DEFEND_DEAD_PILL=false;cfg=CAPTURE_OWN_DEAD_NO_INTERCEPT=true;"
            .. "cfg=BUILDER_POOL_PLACE_NODISPATCH_IDLE=true;"
            .. "cfg=DEFEND_DEAD_SUPPORT=false;cfg=DEFEND_SWEEP_HEAT=false"
local RUN_END = 9000                  -- engine ticks after the start (1 min 30 s)
local P14 = 15                        -- script n = g18 # + 1

-- g18 engine tick 20100. Pills and bases in the map's order (script n =
-- g18 # + 1). o = owner seat (nil = neutral), carry = the seat that holds it.
local PILLS = {
  [0] = { o = 0, a = 0, carry = 0 },   -- in p0's tank
  [1] = { o = 3, a = 15 },             -- (126,116)
  [2] = { o = 0, a = 15 },             -- (139,122)
  [3] = { o = 0, a = 14 },             -- (133,124)
  [4] = { o = 2, a = 12 },             -- (122,140)
  [5] = { o = 0, a = 0, carry = 0 },   -- in p0's tank
  [6] = { o = 1, a = 15 },             -- (124,130)
  [7] = { o = 2, a = 12 },             -- (122,139)
  [8] = { o = 1, a = 0, carry = 1 },   -- in p1's tank
  [9] = { o = 1, a = 0, carry = 1 },   -- in p1's tank
  [10] = { a = 15 },                   -- (123,122) neutral
  [11] = { a = 15 },                   -- (122,122) neutral
  [12] = { o = 0, a = 15 },            -- (138,119)
  [13] = { o = 0, a = 0, carry = 0 },  -- in p0's tank
  [14] = { o = 1, a = 10 },            -- (126,136) THE PILL
  [15] = { o = 2, a = 0, carry = 2 },  -- in p2's tank
}
local BASES = {   -- owner, armour, shells, mines
  [0] = { 3, 90, 90, 90 }, { 2, 90, 90, 90 }, { 2, 90, 90, 90 }, { 1, 90, 90, 90 },
  { 1, 90, 90, 90 }, { 0, 85, 77, 90 }, { 3, 16, 16, 16 }, { 3, 90, 90, 90 },
  { 2, 48, 59, 90 }, { 2, 51, 87, 90 }, { 3, 90, 76, 90 }, { 1, 90, 79, 90 },
  { 1, 90, 90, 90 }, { 0, 90, 78, 90 }, { 0, 90, 68, 90 }, { 3, 90, 78, 90 },
}
local TANKS = {
  [0] = { x = 137, y = 122, dir = 63, armour = 25, shells = 18, mines = 11, trees = 6, team = 1, tok = TOKENS },
  [1] = { x = 131, y = 128, dir = 34, armour = 30, shells = 9, mines = 0, trees = 9, team = 1, tok = TOKENS },
  [2] = { x = 122, y = 142, dir = 24, armour = 40, shells = 16, mines = 0, trees = 22, team = 2, tok = "preset=mast" },
  [3] = { x = 131, y = 141, dir = 221, armour = 35, shells = 23, mines = 0, trees = 20, team = 2, tok = "preset=mast" },
}
local NAMES = { [0] = "HELM Monet", [1] = "HELM Warhol", [2] = "MAST Jet Li", [3] = "MAST Jackie" }

local frame = 0
local spawned = {}
local phase = "setup"
local A = { start = nil, died = nil, lost = nil, ours = nil, last = nil }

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
      if not ok then g.log("G18P14 give_pill #" .. i .. " refused: " .. tostring(e)) end
    elseif s.o then
      local ok, e = g.set_pill_owner(n, s.o)
      if not ok then g.log("G18P14 set_pill_owner #" .. i .. " refused: " .. tostring(e)) end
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
  if u == nil then g.log("G18P14 spawn_bot(p" .. p .. ") failed: " .. tostring(err)) end
end

function on_pill_placed(g, n, p, armour, scripted)
  if scripted or phase ~= "run" then return end
  local pl = g.pill(n)
  g.log(string.format("G18P14 placed tick %d (+%s) pill %d (g18 #%d) by p%d at (%s,%s) armour %d",
    g.tick(), rel(g.tick()), n, n - 1, p, tostring(pl and pl.x), tostring(pl and pl.y), armour))
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if scripted or phase ~= "run" then return end
  g.log(string.format("G18P14 builder died tick %d (+%s) p%d at (%d,%d) killer=%s",
    g.tick(), rel(g.tick()), p, mx, my, tostring(killer)))
end

function on_tank_killed(g, p, killer, cause)
  if phase ~= "run" then return end
  g.log(string.format("G18P14 tank killed tick %d (+%s) p%d killer=%s cause=%s",
    g.tick(), rel(g.tick()), p, tostring(killer), tostring(cause)))
end

local function watch_p14(g, tick)
  local p = g.pill(P14)
  local a = p and p.armour or -1
  local o = p and p.owner
  local key = string.format("a%d o%s t%s", a, tostring(o), tostring(p and p.in_tank))
  if key ~= A.last then
    A.last = key
    g.log(string.format("G18P14 #14 tick %d (+%d) armour=%d owner=%s in_tank=%s at=(%s,%s)",
      tick, tick - A.start, a, tostring(o), tostring(p and p.in_tank),
      tostring(p and p.x), tostring(p and p.y)))
  end
  if not A.died and p and not p.in_tank and a == 0 then A.died = tick - A.start end
  if not A.lost and (not p or (o ~= 0 and o ~= 1)) then A.lost = tick - A.start end
  if A.died and not A.ours and p and p.in_tank and (o == 0 or o == 1) then A.ours = tick - A.start end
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
      local fp = g.pill(P14)
      g.log(string.format("G18P14 start tick %d frame %d #14=(%d,%d) a%d o%s tokens=%s",
        A.start, frame, fp.x, fp.y, fp.armour, tostring(fp.owner), TOKENS))
      phase = "run"
    end
    return
  end

  local rt = tick - A.start
  watch_p14(g, tick)
  if rt % 200 == 0 then
    for p = 0, 3 do
      local t, b = g.tank(p), g.builder(p)
      if t then
        g.log(string.format("G18P14 state +%d p%d (%s,%s) a%s s%s b=%s", rt, p, tostring(t.mx), tostring(t.my),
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
  local s = string.format("p14_died=%s p14_ours_in_tank=%s p14_lost=%s tokens=%s",
    A.died and ("+" .. A.died) or "no", A.ours and ("+" .. A.ours) or "no",
    A.lost and ("+" .. A.lost) or "no", TOKENS)
  g.log("G18P14_RESULT " .. s)
  if A.lost then return false, "#14 taken by the enemy at +" .. A.lost .. "; " .. s end
  return true, s
end
