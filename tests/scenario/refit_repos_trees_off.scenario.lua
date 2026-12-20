-- GATE: ticks=9000 bots=0 ai=yesfull gametype=open
--
-- refit_repos_trees_off -- HELM with REPOS_NEED_TREES=false: expected to show the bug;
--   p0 has 2 trees, wins a reposition, shoots its own pill down and picks it
--   up, then cannot place it (a pill costs 4 trees): the pill is off the board.
-- REFIT pair refit_repos_trees_off / refit_repos_trees_on (2026-12-20).
--
-- Andrew, Dec 20 2026: "Both ideas seem good, can you refit it. you will have
-- to make a scenario as I'm just planning ahead". No game shows it yet, so
-- this arena is made up to show it every run.
--
-- THE BUG (from the code): reposition_vote.lua can_carry_now and
-- goals.lua eval_reposition_pill check carried pills, builder in tank, boat,
-- shells, opening and cooldown, but not trees. A tank with fewer than
-- PILL_PLACE_TREE_COST (4) trees can win the pool, pass the vote, shoot its
-- own pill down and pick it up. Then it cannot place the pill until its
-- builder brings back trees. Where trees are scarce the pill is out of play
-- for a long time (the same trap as HAUL_NO_TREES).
--
-- THE MAP, maps/refit_repos_trees_off.map (the pair's maps are the same file;
-- made by gh_util_tests/work/refit_repostrees/mkmap.py): open grass x 100..152,
-- y 100..152 (centred, so file squares = game squares).
--   Ours (seat 0, solo): 9 back pills in a dense cluster on rows 138 and 142
--   (x 118..134), so the reposition scan finds surplus back pills. Bases
--   (122,148) and (130,148). Start (126,146).
--   Enemy (owner seat 3, no bot): pills (118,114), (126,114), (134,114) and a
--   base at (126,108). They make the front line.
--   Trees are scarce: one 3x3 forest at (101..103, 101..103), about 40
--   squares from the cluster. No other forest.
-- The script gives the tank 40 armour, 40 shells, 2 trees, no mines. No pill
-- anger, health or damage is scripted. Nothing is held after the start.
--
-- Counted (p0 only, unscripted): hits on our own pills, pickups of our own
-- pills (with p0's trees at that moment), and p0's pill places.
--
-- PASS, within the GATE ticks:
--   off (WANT bug): p0 picks up one of our own pills with fewer than 4 trees,
--                   and that pill is off the board (not placed again) for
--                   OFF_MIN engine ticks or more, or to the end of the run.
--   on  (WANT fix): p0 never picks up one of our own pills with fewer than
--                   4 trees.
-- The pair differs only in TOKENS/WANT: off runs cfg=REPOS_NEED_TREES=false,
-- on runs the HELM default (REPOS_NEED_TREES = true).
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).

local TOKENS = "cfg=REPOS_NEED_TREES=false"
local WANT   = "bug"          -- "bug" or "fix"
local TAG    = "REPOSTREES"
local p0     = 0
local TREES  = 2              -- p0's trees at the start (a pill place costs 4)
local NEED   = 4              -- PILL_PLACE_TREE_COST
local OFF_MIN = 3000          -- engine ticks (30 s) a picked-up pill must stay off the board

local A = { stocked = false, start = nil, arm = {}, own = {}, hits = {}, picks = {}, places = 0,
            bad = nil, bad_n = nil, bad_trees = nil, bad_placed = nil, tank_dead = 0, lgm = nil, pos = nil }

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

function on_setup(g)
  local t = { slot = p0, name = "HELM p0", team = 0 }
  if TOKENS ~= "" then t.init = g.init_tokens(TOKENS) end
  g.spawn_bot(t)
  g.log(string.format("%s_ARENA %s pills=%d bases=%d want=%s tokens=%s", TAG,
    GATE_NAME or "?", g.num_pills(), g.num_bases(), WANT, TOKENS))
end

function on_pill_picked_up(g, n, p, scripted)
  if scripted or p ~= p0 or not A.start then return end
  local t = g.tank(p0)
  local own = A.own[n] == true
  local tr = t and t.trees or -1
  g.log(string.format("%s_PICKUP t=%d (+%s) #%d own=%s trees=%d", TAG, g.tick(), rel(g.tick()), n - 1,
    tostring(own), tr))
  if own then
    A.picks[#A.picks + 1] = string.format("#%d@%s/tr%d", n - 1, rel(g.tick()), tr)
    if tr < NEED and not A.bad then A.bad, A.bad_n, A.bad_trees = g.tick(), n, tr end
  end
end

function on_pill_placed(g, n, p, armour, scripted)
  if scripted or p ~= p0 or not A.start then return end
  local pl = g.pill(n)
  local t = g.tank(p0)
  g.log(string.format("%s_PLACED t=%d (+%s) #%d at (%s,%s) trees_after=%s", TAG, g.tick(), rel(g.tick()),
    n - 1, tostring(pl and pl.x), tostring(pl and pl.y), tostring(t and t.trees)))
  A.places = A.places + 1
  if A.bad and n == A.bad_n and not A.bad_placed then A.bad_placed = g.tick() end
end

function on_tank_killed(g, victim, killer, cause, scripted)
  if victim ~= p0 then return end
  A.tank_dead = A.tank_dead + 1
  g.log(string.format("%s_TANK_DIED t=%d (+%s) cause=%s", TAG, g.tick(), rel(g.tick()), tostring(cause)))
end

function on_tick(g, tick)
  local t = g.tank(p0)
  if not A.stocked and t and not t.dead then
    A.stocked = true
    g.set_stocks(p0, { armour = 40, shells = 40, trees = TREES, mines = 0 })
    for n = 1, g.num_pills() do
      local pl = g.pill(n)
      if pl then A.arm[n] = pl.armour end
    end
    A.start = tick
    g.log(string.format("%s_START t=%d p0=(%d,%d) trees=%d want=%s tokens=%s", TAG, tick, t.mx, t.my,
      TREES, WANT, TOKENS))
    return
  end
  if not A.start then return end
  for n = 1, g.num_pills() do
    local pl = g.pill(n)
    if pl and not pl.in_tank then
      A.own[n] = (pl.owner == p0)
      -- A hit on one of our own pills by p0 (the reposition shoot).
      if pl.owner == p0 and A.arm[n] and pl.armour < A.arm[n] then
        g.log(string.format("%s_OWN_HIT t=%d (+%s) #%d (%d,%d) armour=%d trees=%s", TAG, tick, rel(tick),
          n - 1, pl.x, pl.y, pl.armour, tostring(t and t.trees)))
        if not A.hits[n] then A.hits[n] = tick end
      end
      A.arm[n] = pl.armour
    end
  end
  if not t or t.dead then return end
  local b = g.builder(p0)
  local bs = b and b.state
  if bs ~= A.lgm then
    g.log(string.format("%s_LGM t=%d (+%s) %s trees=%d", TAG, tick, rel(tick), tostring(bs), t.trees))
    A.lgm = bs
  end
  local key = t.mx * 256 + t.my
  if key ~= A.pos and (tick - A.start) % 50 == 0 then
    A.pos = key
    g.log(string.format("%s_POS +%d p0=(%d,%d) sh=%d tr=%d carry=%d", TAG, tick - A.start, t.mx, t.my,
      t.shells, t.trees, t.pills))
  end
end

VERDICT_CHECK = function(g)
  local t = g.tank(p0)
  local now = g.tick()
  local off_for = A.bad and ((A.bad_placed or now) - A.bad) or nil
  local nh = 0
  for _ in pairs(A.hits) do nh = nh + 1 end
  g.log(string.format("%s_P0_END trees=%s carry=%s at=(%s,%s) places=%d tank_dead=%d", TAG,
    tostring(t and t.trees), tostring(t and t.pills), tostring(t and t.mx), tostring(t and t.my),
    A.places, A.tank_dead))
  g.log(string.format("%s_END t=%d (+%s)", TAG, now, rel(now)))
  local s = string.format("own_hit=%d own_picks=%s bad=#%s trees=%s off_for=%s placed=%s",
    nh, (#A.picks > 0) and table.concat(A.picks, ",") or "-", tostring(A.bad_n and A.bad_n - 1),
    tostring(A.bad_trees), tostring(off_for), rel(A.bad_placed))
  g.log(TAG .. "_RESULT " .. s)
  local bug = A.bad ~= nil and (off_for >= OFF_MIN or not A.bad_placed)
  if WANT == "bug" then
    return bug, (bug and "p0 picked up its own pill without trees (the bug shows): "
                      or "no tree-less pickup kept off the board: ") .. s
  end
  return A.bad == nil, s
end
